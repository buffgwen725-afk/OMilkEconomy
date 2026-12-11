// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Config.h"
#include "OME/Integrations.h"

#include <nlohmann/json.hpp>

#include <REL/Module.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <map>
#include <string_view>

namespace
{
    using json = nlohmann::json;

    constexpr int kSettingsSchemaVersion = 18;

    [[nodiscard]] bool readSettingsFile(
        const std::filesystem::path& a_path, json& a_root)
    {
        std::ifstream stream(a_path);
        if (!stream) {
            return false;
        }
        try {
            stream >> a_root;
        } catch (const json::exception&) {
            return false;
        }
        return a_root.is_object();
    }

    // MCM Helper / UIHOLD - Mod settings bridge. The config JSON shipped in
    // Data/MCM/Config/OMilkEconomy writes Data/MCM/Settings/OMilkEconomy.ini;
    // these helpers keep the subset in sync with settings.json. When UIHOLD is
    // absent and the INI does not exist, nothing is read or written, so the
    // normal SMF menu remains the only settings UI.
    using IniSections =
        std::map<std::string, std::map<std::string, std::string>>;

    [[nodiscard]] std::string trimCopy(std::string a_text)
    {
        const auto notSpace = [](unsigned char a_char) {
            return std::isspace(a_char) == 0;
        };
        a_text.erase(a_text.begin(),
            std::find_if(a_text.begin(), a_text.end(), notSpace));
        a_text.erase(
            std::find_if(a_text.rbegin(), a_text.rend(), notSpace).base(),
            a_text.end());
        return a_text;
    }

    [[nodiscard]] bool readIniFile(const std::filesystem::path& a_path,
        IniSections& a_out)
    {
        std::ifstream stream(a_path);
        if (!stream) {
            return false;
        }
        std::string line;
        std::string section;
        while (std::getline(stream, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            line = trimCopy(std::move(line));
            if (line.empty() || line.front() == ';' || line.front() == '#') {
                continue;
            }
            if (line.front() == '[' && line.back() == ']') {
                section = trimCopy(line.substr(1, line.size() - 2));
                continue;
            }
            const auto equals = line.find('=');
            if (equals == std::string::npos || section.empty()) {
                continue;
            }
            auto key = trimCopy(line.substr(0, equals));
            auto value = trimCopy(line.substr(equals + 1));
            if (value.size() >= 2 &&
                ((value.front() == '"' && value.back() == '"') ||
                    (value.front() == '\'' && value.back() == '\''))) {
                value = value.substr(1, value.size() - 2);
            }
            if (!key.empty()) {
                a_out[section][key] = value;
            }
        }
        return true;
    }

    [[nodiscard]] std::optional<std::string> iniString(
        const IniSections& a_ini, std::string_view a_section,
        std::string_view a_key)
    {
        const auto section = a_ini.find(std::string(a_section));
        if (section == a_ini.end()) {
            return std::nullopt;
        }
        const auto key = section->second.find(std::string(a_key));
        if (key == section->second.end()) {
            return std::nullopt;
        }
        return key->second;
    }

    [[nodiscard]] std::optional<double> iniNumber(const IniSections& a_ini,
        std::string_view a_section, std::string_view a_key)
    {
        const auto text = iniString(a_ini, a_section, a_key);
        if (!text) {
            return std::nullopt;
        }
        try {
            std::size_t consumed = 0;
            const auto  value = std::stod(*text, &consumed);
            if (consumed != text->size()) {
                return std::nullopt;
            }
            return value;
        } catch (...) {
            return std::nullopt;
        }
    }

    [[nodiscard]] std::optional<bool> iniBool(const IniSections& a_ini,
        std::string_view a_section, std::string_view a_key)
    {
        auto text = iniString(a_ini, a_section, a_key);
        if (!text) {
            return std::nullopt;
        }
        for (auto& character : *text) {
            character = static_cast<char>(
                std::tolower(static_cast<unsigned char>(character)));
        }
        if (*text == "1" || *text == "true" || *text == "yes" ||
            *text == "on") {
            return true;
        }
        if (*text == "0" || *text == "false" || *text == "no" ||
            *text == "off") {
            return false;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::filesystem::path> mcmSettingsPath()
    {
        const auto data = OME::Config::DataDirectory();
        if (!data) {
            return std::nullopt;
        }
        // <Data>/SKSE/Plugins/OMilkEconomy -> <Data>
        const auto dataRoot = data->parent_path().parent_path().parent_path();
        return dataRoot / "MCM" / "Settings" / "OMilkEconomy.ini";
    }

    void applyMcmBridge(OME::Settings& a_settings)
    {
        const auto path = mcmSettingsPath();
        if (!path || !std::filesystem::exists(*path)) {
            return;
        }

        IniSections ini;
        if (!readIniFile(*path, ini)) {
            SKSE::log::warn("OME: could not read MCM bridge {}",
                path->string());
            return;
        }

        const auto number = [&](std::string_view a_section,
                                std::string_view a_key) {
            return iniNumber(ini, a_section, a_key);
        };
        const auto flag = [&](std::string_view a_section,
                              std::string_view a_key) {
            return iniBool(ini, a_section, a_key);
        };
        const auto text = [&](std::string_view a_section,
                              std::string_view a_key) {
            return iniString(ini, a_section, a_key);
        };

        if (const auto value = text("General", "sLanguage")) {
            a_settings.general.language = *value;
        }
        if (const auto value = flag("General", "bDebugEnabled")) {
            a_settings.general.debugEnabled = *value;
        }
        if (const auto value = flag("General", "bLogToFile")) {
            a_settings.general.logToFile = *value;
        }

        if (const auto value = number("Production", "iUnitsPerLiter")) {
            a_settings.production.unitsPerLiter =
                static_cast<int>((std::clamp)(*value, 1.0, 10000.0));
        }
        if (const auto value = number("Production", "iBaseCapacityUnits")) {
            a_settings.production.baseCapacityUnits =
                static_cast<int>((std::clamp)(*value, 1.0, 100000.0));
        }
        if (const auto value = number("Production", "iSemenBaseCapacityUnits")) {
            a_settings.production.semenBaseCapacityUnits =
                static_cast<int>((std::clamp)(*value, 1.0, 100000.0));
        }
        if (const auto value = number("Production", "iInitialMilkMaidPercent")) {
            a_settings.production.initialMilkMaidPercent =
                static_cast<int>((std::clamp)(*value, 0.0, 100.0));
        }
        if (const auto value = number("Production", "fNpcUpdateIntervalHours")) {
            a_settings.production.npcUpdateIntervalHours =
                (std::clamp)(*value, 0.0, 168.0);
        }
        if (const auto value = number("Production", "iReadyMilkPercent")) {
            a_settings.production.readyMilkPercent =
                static_cast<int>((std::clamp)(*value, 0.0, 100.0));
        }
        if (const auto value = number("Production", "iReadySemenPercent")) {
            a_settings.production.readySemenPercent =
                static_cast<int>((std::clamp)(*value, 0.0, 100.0));
        }
        if (const auto value = flag("Production", "bRateEqualsCapacity")) {
            a_settings.production.rateEqualsCapacity = *value;
        }
        if (const auto value = flag("Production", "bSemenRateEqualsCapacity")) {
            a_settings.production.semenRateEqualsCapacity = *value;
        }
        if (const auto value = number("Production", "fLimitGainUnitsPerLiterProduced")) {
            a_settings.production.limitGainUnitsPerLiterProduced =
                (std::clamp)(*value, 0.0, 100000.0);
        }
        if (const auto value = number("Production", "fSemenLimitGainUnitsPerLiterProduced")) {
            a_settings.production.semenLimitGainUnitsPerLiterProduced =
                (std::clamp)(*value, 0.0, 100000.0);
        }
        if (const auto value = number("Production", "fFutaProductionMultiplier")) {
            a_settings.production.futaProductionMultiplier =
                (std::clamp)(*value, 0.0, 5.0);
        }

        if (const auto value = number("Quality", "fQualityBaseMultiplier")) {
            a_settings.quality.baseMultiplier =
                (std::clamp)(*value, 0.05, 5.0);
        }
        if (const auto value = number("Quality", "fQualityPerLiter")) {
            a_settings.quality.perLiter = (std::clamp)(*value, 0.0, 1.0);
        }
        if (const auto value = number("Quality", "fQualityMaxMultiplier")) {
            a_settings.quality.maxMultiplier =
                (std::clamp)(*value, 0.1, 10.0);
        }
        if (const auto value = flag("Quality", "bQualityAffectsPotency")) {
            a_settings.quality.affectsPotency = *value;
        }
        if (const auto value = flag("Quality", "bQualityAffectsPrice")) {
            a_settings.quality.affectsPrice = *value;
        }

        if (const auto value = number("Economy", "iNpcSaleThresholdPercent")) {
            a_settings.economy.npcSaleThresholdPercent =
                static_cast<int>((std::clamp)(*value, 0.0, 100.0));
        }
        if (const auto value = number("Economy", "fNpcSaleFractionOfFullness")) {
            a_settings.economy.npcSaleFractionOfFullness =
                (std::clamp)(*value, 0.0, 1.0);
        }
        if (const auto value = number("Economy", "iNpcSaleCooldownHours")) {
            a_settings.economy.npcSaleCooldownHours =
                static_cast<int>((std::clamp)(*value, 0.0, 720.0));
        }
        if (const auto value = number("Economy", "iNpcSemenSaleThresholdPercent")) {
            a_settings.economy.npcSemenSaleThresholdPercent =
                static_cast<int>((std::clamp)(*value, 0.0, 100.0));
        }
        if (const auto value = number("Economy", "fNpcSemenSaleFractionOfFullness")) {
            a_settings.economy.npcSemenSaleFractionOfFullness =
                (std::clamp)(*value, 0.0, 1.0);
        }
        if (const auto value = number("Economy", "iNpcSemenSaleCooldownHours")) {
            a_settings.economy.npcSemenSaleCooldownHours =
                static_cast<int>((std::clamp)(*value, 0.0, 720.0));
        }
        if (const auto value = number("Economy", "fNpcSaleLitersPerExtraJar")) {
            a_settings.economy.npcSaleLitersPerExtraJar =
                (std::clamp)(*value, 0.1, 100.0);
        }
        if (const auto value = number("Economy", "fNpcSaleSkillBonusPercent")) {
            a_settings.economy.npcSaleSkillBonusPercent =
                (std::clamp)(*value, 0.0, 200.0);
        }
        if (const auto value = number("Economy", "fNpcSaleSkillFloorPercent")) {
            a_settings.economy.npcSaleSkillFloorPercent =
                (std::clamp)(*value, 0.0, 100.0);
        }
        if (const auto value = number("Economy", "fNpcSaleVolumeVariancePercent")) {
            a_settings.economy.npcSaleVolumeVariancePercent =
                (std::clamp)(*value, 0.0, 90.0);
        }
        if (const auto value = number("Economy",
                "iNpcPurchaseBaseChancePercent")) {
            a_settings.economy.npcPurchaseBaseChancePercent =
                static_cast<int>((std::clamp)(*value, 0.0, 100.0));
        }
        if (const auto value = flag("Economy", "bMarketSaturationEnabled")) {
            a_settings.economy.marketSaturationEnabled = *value;
        }
        if (const auto value = number("Economy", "fMarketSaturationPenaltyPerLiterPercent")) {
            a_settings.economy.marketSaturationPenaltyPerLiterPercent =
                (std::clamp)(*value, 0.0, 100.0);
        }
        if (const auto value = number("Economy", "fMarketSaturationMaxPenaltyPercent")) {
            a_settings.economy.marketSaturationMaxPenaltyPercent =
                (std::clamp)(*value, 0.0, 100.0);
        }
        if (const auto value = number("Economy", "fMarketSaturationRecoveryHours")) {
            a_settings.economy.marketSaturationRecoveryHours =
                (std::clamp)(*value, 0.0, 8760.0);
        }

        if (const auto value = flag("HUD", "bIWantWidgets")) {
            a_settings.hud.iWantWidgets = *value;
        }
        if (const auto value = flag("HUD", "bShowConversionBar")) {
            a_settings.hud.showConversionBar = *value;
        }
        if (const auto value = number("HUD", "iWidgetRelevanceMode")) {
            a_settings.hud.widgetRelevanceMode =
                static_cast<int>((std::clamp)(*value, 0.0, 3.0));
        }
        if (const auto value = number("HUD", "iWidgetRelevancePercent")) {
            a_settings.hud.widgetRelevancePercent =
                static_cast<int>((std::clamp)(*value, 0.0, 100.0));
        }
        if (const auto value = number("HUD", "iWidgetBarLabelMode")) {
            a_settings.hud.widgetBarLabelMode =
                static_cast<int>((std::clamp)(*value, 0.0, 3.0));
        }
        if (const auto value = number("HUD", "iWidgetX")) {
            a_settings.hud.widgetX =
                static_cast<int>((std::clamp)(*value, -2000.0, 4000.0));
        }
        if (const auto value = number("HUD", "iWidgetY")) {
            a_settings.hud.widgetY =
                static_cast<int>((std::clamp)(*value, -2000.0, 4000.0));
        }
        if (const auto value = number("HUD", "iWidgetScalePercent")) {
            a_settings.hud.widgetScalePercent =
                static_cast<int>((std::clamp)(*value, 1.0, 200.0));
        }

        if (const auto value = flag("Extraction", "bArmorAutoEnabled")) {
            a_settings.extraction.armorAutoEnabled = *value;
        }
        if (const auto value = number("Extraction", "fArmorIntervalHours")) {
            a_settings.extraction.armorIntervalHours =
                (std::clamp)(*value, 0.01, 168.0);
        }
        if (const auto value = number("Extraction", "fArmorUnitsPerTick")) {
            a_settings.extraction.armorUnitsPerTick =
                (std::clamp)(*value, 0.1, 10000.0);
        }

        if (const auto value = text("Integrations", "sOstimMinVersion")) {
            a_settings.integrations.ostimMinVersion = *value;
        }
        if (const auto value = flag("Integrations", "bOstimNoFurniture")) {
            a_settings.integrations.ostimNoFurniture = *value;
        }
        if (const auto value = flag("Integrations", "bOstimNoAutoMode")) {
            a_settings.integrations.ostimNoAutoMode = *value;
        }

        SKSE::log::info("OME: settings bridge applied from {}",
            path->string());
    }

    void writeMcmBridge(const OME::Settings& a_settings)
    {
        const auto path = mcmSettingsPath();
        if (!path) {
            return;
        }
        const bool exists = std::filesystem::exists(*path);
        const bool uihold = OME::Integrations::IsDetected(
            OME::Integrations::ID::UIHOLD);
        if (!exists && !uihold) {
            return;
        }

        std::error_code ec;
        std::filesystem::create_directories(path->parent_path(), ec);
        if (ec) {
            SKSE::log::warn(
                "OME: cannot create MCM settings directory {}: {}",
                path->parent_path().string(), ec.message());
            return;
        }
        std::ofstream stream(*path, std::ios::trunc);
        if (!stream) {
            SKSE::log::warn("OME: cannot write MCM bridge {}", path->string());
            return;
        }

        stream << "; OMilkEconomy settings bridge for UIHOLD - Mod settings "
                  "and MCM Helper.\n";
        stream << "; Generated from settings.json; manual edits are "
                  "overwritten on save.\n\n";
        stream << "[General]\n";
        stream << "sLanguage = " << a_settings.general.language << '\n';
        stream << "bDebugEnabled = "
               << (a_settings.general.debugEnabled ? 1 : 0) << '\n';
        stream << "bLogToFile = "
               << (a_settings.general.logToFile ? 1 : 0) << "\n\n";

        stream << "[Production]\n";
        stream << "iUnitsPerLiter = "
               << a_settings.production.unitsPerLiter << '\n';
        stream << "iBaseCapacityUnits = "
               << a_settings.production.baseCapacityUnits << '\n';
        stream << "iSemenBaseCapacityUnits = "
               << a_settings.production.semenBaseCapacityUnits << '\n';
        stream << "iInitialMilkMaidPercent = "
               << a_settings.production.initialMilkMaidPercent << '\n';
        stream << std::format("fNpcUpdateIntervalHours = {:.6f}\n",
            a_settings.production.npcUpdateIntervalHours);
        stream << "iReadyMilkPercent = "
               << a_settings.production.readyMilkPercent << '\n';
        stream << "iReadySemenPercent = "
               << a_settings.production.readySemenPercent << '\n';
        stream << "bRateEqualsCapacity = "
               << (a_settings.production.rateEqualsCapacity ? 1 : 0) << '\n';
        stream << "bSemenRateEqualsCapacity = "
               << (a_settings.production.semenRateEqualsCapacity ? 1 : 0)
               << '\n';
        stream << std::format("fLimitGainUnitsPerLiterProduced = {:.3f}\n",
            a_settings.production.limitGainUnitsPerLiterProduced);
        stream << std::format("fSemenLimitGainUnitsPerLiterProduced = {:.3f}\n",
            a_settings.production.semenLimitGainUnitsPerLiterProduced);
        stream << std::format("fFutaProductionMultiplier = {:.3f}\n",
            a_settings.production.futaProductionMultiplier) << "\n\n";

        stream << "[Quality]\n";
        stream << std::format("fQualityBaseMultiplier = {:.6f}\n",
            a_settings.quality.baseMultiplier);
        stream << std::format("fQualityPerLiter = {:.6f}\n",
            a_settings.quality.perLiter);
        stream << std::format("fQualityMaxMultiplier = {:.6f}\n",
            a_settings.quality.maxMultiplier);
        stream << "bQualityAffectsPotency = "
               << (a_settings.quality.affectsPotency ? 1 : 0) << '\n';
        stream << "bQualityAffectsPrice = "
               << (a_settings.quality.affectsPrice ? 1 : 0) << "\n\n";

        stream << "[Economy]\n";
        stream << "iNpcSaleThresholdPercent = "
               << a_settings.economy.npcSaleThresholdPercent << '\n';
        stream << std::format("fNpcSaleFractionOfFullness = {:.6f}\n",
            a_settings.economy.npcSaleFractionOfFullness);
        stream << "iNpcSaleCooldownHours = "
               << a_settings.economy.npcSaleCooldownHours << '\n';
        stream << "iNpcSemenSaleThresholdPercent = "
               << a_settings.economy.npcSemenSaleThresholdPercent << '\n';
        stream << std::format("fNpcSemenSaleFractionOfFullness = {:.6f}\n",
            a_settings.economy.npcSemenSaleFractionOfFullness);
        stream << "iNpcSemenSaleCooldownHours = "
               << a_settings.economy.npcSemenSaleCooldownHours << '\n';
        stream << std::format("fNpcSaleLitersPerExtraJar = {:.3f}\n",
            a_settings.economy.npcSaleLitersPerExtraJar);
        stream << std::format("fNpcSaleSkillBonusPercent = {:.3f}\n",
            a_settings.economy.npcSaleSkillBonusPercent);
        stream << std::format("fNpcSaleSkillFloorPercent = {:.3f}\n",
            a_settings.economy.npcSaleSkillFloorPercent);
        stream << std::format("fNpcSaleVolumeVariancePercent = {:.3f}\n",
            a_settings.economy.npcSaleVolumeVariancePercent);
        stream << "iNpcPurchaseBaseChancePercent = "
               << a_settings.economy.npcPurchaseBaseChancePercent << '\n';
        stream << "bMarketSaturationEnabled = "
               << (a_settings.economy.marketSaturationEnabled ? 1 : 0)
               << '\n';
        stream << std::format("fMarketSaturationPenaltyPerLiterPercent = {:.3f}\n",
            a_settings.economy.marketSaturationPenaltyPerLiterPercent);
        stream << std::format("fMarketSaturationMaxPenaltyPercent = {:.3f}\n",
            a_settings.economy.marketSaturationMaxPenaltyPercent);
        stream << std::format("fMarketSaturationRecoveryHours = {:.3f}\n",
            a_settings.economy.marketSaturationRecoveryHours) << "\n\n";

        stream << "[HUD]\n";
        stream << "bIWantWidgets = "
               << (a_settings.hud.iWantWidgets ? 1 : 0) << '\n';
        stream << "bShowConversionBar = "
               << (a_settings.hud.showConversionBar ? 1 : 0) << '\n';
        stream << "iWidgetRelevanceMode = "
               << a_settings.hud.widgetRelevanceMode << '\n';
        stream << "iWidgetRelevancePercent = "
               << a_settings.hud.widgetRelevancePercent << '\n';
        stream << "iWidgetBarLabelMode = "
               << a_settings.hud.widgetBarLabelMode << '\n';
        stream << "iWidgetX = " << a_settings.hud.widgetX << '\n';
        stream << "iWidgetY = " << a_settings.hud.widgetY << '\n';
        stream << "iWidgetScalePercent = "
               << a_settings.hud.widgetScalePercent << "\n\n";

        stream << "[Extraction]\n";
        stream << "bArmorAutoEnabled = "
               << (a_settings.extraction.armorAutoEnabled ? 1 : 0) << '\n';
        stream << std::format("fArmorIntervalHours = {:.6f}\n",
            a_settings.extraction.armorIntervalHours);
        stream << std::format("fArmorUnitsPerTick = {:.6f}\n",
            a_settings.extraction.armorUnitsPerTick) << "\n\n";

        stream << "[Integrations]\n";
        stream << "sOstimMinVersion = "
               << a_settings.integrations.ostimMinVersion << '\n';
        stream << "bOstimNoFurniture = "
               << (a_settings.integrations.ostimNoFurniture ? 1 : 0) << '\n';
        stream << "bOstimNoAutoMode = "
               << (a_settings.integrations.ostimNoAutoMode ? 1 : 0) << '\n';

        SKSE::log::info("OME: settings bridge written to {}", path->string());
    }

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

    // Final safety net after loading settings.json. The menu constrains most
    // values, but a hand-edited or migrated file can still contain zero
    // divisors, out-of-range percentages or invalid enum indices.
    void sanitizeSettings(OME::Settings& a_settings)
    {
        using std::clamp;

        auto& p = a_settings.production;
        p.unitsPerLiter = clamp(p.unitsPerLiter, 1, 1000);
        p.uiDecimalPlaces = clamp(p.uiDecimalPlaces, 0, 3);
        p.baseCapacityUnits = clamp(p.baseCapacityUnits, 1, 1000000);
        p.semenBaseCapacityUnits = clamp(p.semenBaseCapacityUnits, 1, 1000000);
        p.limitGainUnitsPerLiterProduced =
            clamp(p.limitGainUnitsPerLiterProduced, 0.0, 100000.0);
        p.semenLimitGainUnitsPerLiterProduced =
            clamp(p.semenLimitGainUnitsPerLiterProduced, 0.0, 100000.0);
        p.futaProductionMultiplier =
            clamp(p.futaProductionMultiplier, 0.0, 10.0);
        p.initialMilkMaidPercent = clamp(p.initialMilkMaidPercent, 0, 100);
        p.npcUpdateIntervalHours = clamp(p.npcUpdateIntervalHours, 0.0, 720.0);
        p.npcCatchupMaxPerTick = clamp(p.npcCatchupMaxPerTick, 1, 64);
        p.readyMilkPercent = clamp(p.readyMilkPercent, 0, 100);
        p.readySemenPercent = clamp(p.readySemenPercent, 0, 100);
        p.consumptionThresholdPercent =
            clamp(p.consumptionThresholdPercent, 0, 100);
        p.consumptionWindowHours = clamp(p.consumptionWindowHours, 0, 8760);
        p.pregnancyConsumptionThresholdPercent =
            clamp(p.pregnancyConsumptionThresholdPercent, 0, 100);
        for (auto& milestone : p.noticeMilestonesPercent) {
            milestone = clamp(milestone, 0, 100);
        }
        std::sort(p.noticeMilestonesPercent.begin(),
            p.noticeMilestonesPercent.end());
        p.slowdownStartPercent = clamp(p.slowdownStartPercent, 0, 100);
        p.slowdownPercentPerExtraPercent =
            clamp(p.slowdownPercentPerExtraPercent, 0, 100);
        p.slowdownCapPercent = clamp(p.slowdownCapPercent, 0, 100);
        p.discomfortDefensePercent =
            clamp(p.discomfortDefensePercent, 0.0, 100.0);
        p.discomfortHealthPercent =
            clamp(p.discomfortHealthPercent, 0.0, 100.0);
        p.discomfortArousalPerMinute =
            clamp(p.discomfortArousalPerMinute, 0.0, 1000.0);
        p.weightKgPerLiter = clamp(p.weightKgPerLiter, 0, 10);
        p.denseUnlockLiters = clamp(p.denseUnlockLiters, 0, 1000000);
        p.denseChanceAtUnlockPercent =
            clamp(p.denseChanceAtUnlockPercent, 0, 100);
        p.denseChancePerLiterPercent =
            clamp(p.denseChancePerLiterPercent, 0, 100);
        p.denseChanceMaxPercent = clamp(p.denseChanceMaxPercent, 0, 100);
        p.milkSelfCancelKey = clamp(p.milkSelfCancelKey, 0, 511);
        p.pregnancyProductionMultiplier =
            clamp(p.pregnancyProductionMultiplier, 0.0, 10.0);
        p.pregnancyProductionBonusMultiplier =
            clamp(p.pregnancyProductionBonusMultiplier, 0.0, 10.0);

        auto& q = a_settings.quality;
        q.baseMultiplier = clamp(q.baseMultiplier, 0.1, 5.0);
        q.perLiter = clamp(q.perLiter, 0.0, 1.0);
        q.maxMultiplier = clamp(q.maxMultiplier, q.baseMultiplier, 5.0);

        auto& e = a_settings.economy;
        e.npcSaleThresholdPercent = clamp(e.npcSaleThresholdPercent, 0, 100);
        e.npcSaleFractionOfFullness = clamp(e.npcSaleFractionOfFullness, 0.0, 1.0);
        e.npcSaleCooldownHours = (std::max)(0, e.npcSaleCooldownHours);
        e.npcSaleLitersPerExtraJar = clamp(e.npcSaleLitersPerExtraJar, 0.1, 100.0);
        e.npcSaleSkillBonusPercent = clamp(e.npcSaleSkillBonusPercent, 0.0, 200.0);
        e.npcSaleSkillFloorPercent = clamp(e.npcSaleSkillFloorPercent, 0.0, 100.0);
        e.npcSaleVolumeVariancePercent =
            clamp(e.npcSaleVolumeVariancePercent, 0.0, 90.0);
        e.npcSemenSaleThresholdPercent =
            clamp(e.npcSemenSaleThresholdPercent, 0, 100);
        e.npcSemenSaleFractionOfFullness =
            clamp(e.npcSemenSaleFractionOfFullness, 0.0, 1.0);
        e.npcSemenSaleCooldownHours = (std::max)(0, e.npcSemenSaleCooldownHours);
        e.npcSaleRadius = (std::max)(0.0, e.npcSaleRadius);
        e.cutTalkCooldownHours = (std::max)(0, e.cutTalkCooldownHours);
        e.npcPurchaseBaseChancePercent =
            clamp(e.npcPurchaseBaseChancePercent, 0, 100);
        e.npcPurchaseVendorSkillScale =
            (std::max)(0.0, e.npcPurchaseVendorSkillScale);
        e.npcPurchasePlayerSpeechScale =
            (std::max)(0.0, e.npcPurchasePlayerSpeechScale);
        e.npcPurchaseTrendRangePercent =
            clamp(e.npcPurchaseTrendRangePercent, 0.0, 100.0);
        e.npcPurchaseTrendPeriodHours =
            (std::max)(1, e.npcPurchaseTrendPeriodHours);
        e.npcPurchaseQualityBonusPerTier =
            (std::max)(0.0, e.npcPurchaseQualityBonusPerTier);
        e.npcPurchaseFailCooldownHours =
            (std::max)(0, e.npcPurchaseFailCooldownHours);
        e.npcVendorSkillGainPerSale = (std::max)(0.0, e.npcVendorSkillGainPerSale);
        e.npcVendorSkillMax = clamp(e.npcVendorSkillMax, 1, 100);
        e.marketSaturationPenaltyPerLiterPercent =
            clamp(e.marketSaturationPenaltyPerLiterPercent, 0.0, 10.0);
        e.marketSaturationMaxPenaltyPercent =
            clamp(e.marketSaturationMaxPenaltyPercent, 0.0, 100.0);
        e.marketSaturationRecoveryHours =
            clamp(e.marketSaturationRecoveryHours, 0.0, 8760.0);
        e.vendorPriceAlchemist = clamp(e.vendorPriceAlchemist, 0.0, 10.0);
        e.vendorPriceInnkeeper = clamp(e.vendorPriceInnkeeper, 0.0, 10.0);
        e.vendorPriceFood = clamp(e.vendorPriceFood, 0.0, 10.0);
        e.vendorPriceGeneral = clamp(e.vendorPriceGeneral, 0.0, 10.0);
        e.vendorPriceFletcher = clamp(e.vendorPriceFletcher, 0.0, 10.0);
        e.vendorPriceTailor = clamp(e.vendorPriceTailor, 0.0, 10.0);
        e.vendorPriceBlacksmith = clamp(e.vendorPriceBlacksmith, 0.0, 10.0);
        e.vendorPriceCaravan = clamp(e.vendorPriceCaravan, 0.0, 10.0);
        e.workTalkCooldownHours = (std::max)(0, e.workTalkCooldownHours);
        e.scoldRefusalReduction = clamp(e.scoldRefusalReduction, 0.0, 1.0);
        e.scoldVendorSkillLoss = (std::max)(0.0, e.scoldVendorSkillLoss);
        e.rewardRefusalReduction = clamp(e.rewardRefusalReduction, 0.0, 1.0);
        e.rewardVendorSkillGain = (std::max)(0.0, e.rewardVendorSkillGain);
        e.rewardGoldCost = (std::max)(0, e.rewardGoldCost);
        e.fullnessReductionPerLiter =
            (std::max)(0, e.fullnessReductionPerLiter);
        e.conversionBonusBasePercent =
            clamp(e.conversionBonusBasePercent, 0.0, 500.0);
        e.addictionSaleBonusPercent =
            clamp(e.addictionSaleBonusPercent, 0.0, 100.0);
        // Zero would divide in the addiction and jar calculations.
        e.addictionLitersPerLevel =
            clamp(e.addictionLitersPerLevel, 0.001, 1000.0);
        e.fhuBoostPerUnit = clamp(e.fhuBoostPerUnit, 0.0, 10.0);
        e.fhuMaxBoostPercent = clamp(e.fhuMaxBoostPercent, 0.0, 500.0);
        e.ostimBaseDoseUnits = clamp(e.ostimBaseDoseUnits, 0.0, 1000.0);
        e.ostimSpeedScalePerLevel =
            clamp(e.ostimSpeedScalePerLevel, 0.0, 10.0);
        e.ostimOrgasmBonusUnits =
            clamp(e.ostimOrgasmBonusUnits, 0.0, 1000.0);
        e.ostimSceneCooldownMs = (std::max)(0, e.ostimSceneCooldownMs);
        e.ostimMinIntervalMs = (std::max)(0, e.ostimMinIntervalMs);
        e.ostimOrgasmCooldownMs = (std::max)(0, e.ostimOrgasmCooldownMs);
        e.jarLitersPerJar = clamp(e.jarLitersPerJar, 0.001, 100.0);
        for (auto& fluid : e.fluids) {
            if (fluid.key.empty()) {
                fluid.key = std::format("fluid{}", fluid.id);
            }
            fluid.potency = clamp(fluid.potency, 0.0, 100.0);
            fluid.pricePerLiter = (std::max)(0, fluid.pricePerLiter);
            if (fluid.purchasePrice) {
                fluid.purchasePrice = (std::max)(0, *fluid.purchasePrice);
            }
        }

        auto& x = a_settings.extraction;
        x.armorIntervalHours = clamp(x.armorIntervalHours, 0.01, 24.0);
        x.armorUnitsPerTick = clamp(x.armorUnitsPerTick, 0.0, 1000.0);
        for (auto* list : { &x.milkKeywords, &x.semenKeywords }) {
            list->erase(std::remove_if(list->begin(), list->end(),
                            [](const std::string& value) {
                                return value.empty();
                            }),
                list->end());
        }

        auto& c = a_settings.controller;
        c.modifierButton = clamp(c.modifierButton, 0, 0xFFFF);
        c.milkSelfButton = clamp(c.milkSelfButton, 0, 0xFFFF);
        c.extractButton = clamp(c.extractButton, 0, 0xFFFF);
        c.sellButton = clamp(c.sellButton, 0, 0xFFFF);
        c.manageButton = clamp(c.manageButton, 0, 0xFFFF);
        c.extractUnits = clamp(c.extractUnits, 0.0, 500.0);

        auto& d = a_settings.dialogue;
        d.milkBaseChancePercent = clamp(d.milkBaseChancePercent, 0, 100);
        d.milkSpeechScale = clamp(d.milkSpeechScale, 0.0, 10.0);
        d.milkFullnessBonusPercent =
            clamp(d.milkFullnessBonusPercent, 0, 100);
        d.milkFailCooldownHours = (std::max)(0, d.milkFailCooldownHours);
        d.saleBaseChancePercent = clamp(d.saleBaseChancePercent, 0, 100);
        d.saleSpeechScale = clamp(d.saleSpeechScale, 0.0, 10.0);
        d.saleFailCooldownHours = (std::max)(0, d.saleFailCooldownHours);
        d.denseBaseChancePercent = clamp(d.denseBaseChancePercent, 0, 100);
        d.denseSpeechScale = clamp(d.denseSpeechScale, 0.0, 10.0);
        d.denseFailCooldownHours = (std::max)(0, d.denseFailCooldownHours);
        d.forceFailAggressiveChancePercent =
            clamp(d.forceFailAggressiveChancePercent, 0, 100);
        d.speechValue = clamp(d.speechValue, 0.0, 100.0);
        d.npcOfferPlayerIntervalHours =
            (std::max)(0.0, d.npcOfferPlayerIntervalHours);
        d.npcOfferPlayerRadius = (std::max)(0.0, d.npcOfferPlayerRadius);
        d.npcOfferPlayerMinFullnessPercent =
            clamp(d.npcOfferPlayerMinFullnessPercent, 0, 100);
        d.npcOfferPlayerUnits = (std::max)(0.0, d.npcOfferPlayerUnits);
        d.npcOfferPlayerSemenMinFullnessPercent =
            clamp(d.npcOfferPlayerSemenMinFullnessPercent, 0, 100);
        d.npcOfferPlayerSemenUnits =
            (std::max)(0.0, d.npcOfferPlayerSemenUnits);
        d.consentRecentMilkingHours =
            clamp(d.consentRecentMilkingHours, 0.0, 168.0);
        d.consentRecentMilkingPenaltyPercent =
            clamp(d.consentRecentMilkingPenaltyPercent, 0.0, 100.0);
        d.consentArousalBonusPercent =
            clamp(d.consentArousalBonusPercent, 0.0, 100.0);
        d.consentArousalThresholdPercent =
            clamp(d.consentArousalThresholdPercent, 0, 100);

        auto& a = a_settings.addiction;
        a.gainMultiplier = clamp(a.gainMultiplier, 0.0, 100.0);
        a.decayPercentPerDay = clamp(a.decayPercentPerDay, 0.0, 100.0);
        a.playerCompulsionThresholdPercent =
            clamp(a.playerCompulsionThresholdPercent, 0, 100);
        a.playerCompulsionDoseUnits =
            (std::max)(0.0, a.playerCompulsionDoseUnits);
        a.withdrawalThresholdPercent =
            clamp(a.withdrawalThresholdPercent, 0, 100);
        a.withdrawalAfterHours =
            clamp(a.withdrawalAfterHours, 0.0, 8760.0);
        a.withdrawalSpeechPenalty =
            clamp(a.withdrawalSpeechPenalty, 0.0, 100.0);
        a.withdrawalSalePenaltyPercent =
            clamp(a.withdrawalSalePenaltyPercent, 0.0, 100.0);
        a.withdrawalNoticeHours =
            clamp(a.withdrawalNoticeHours, 0.0, 720.0);

        auto& i = a_settings.integrations;
        i.fhuPollSeconds = clamp(i.fhuPollSeconds, 2, 300);

        auto& h = a_settings.hud;
        h.widgetRelevanceMode = clamp(h.widgetRelevanceMode, 0, 3);
        h.widgetRelevancePercent = clamp(h.widgetRelevancePercent, 0, 100);
        h.widgetBarLabelMode = clamp(h.widgetBarLabelMode, 0, 3);
        h.widgetStyleMode = clamp(h.widgetStyleMode, 0, 1);
        h.widgetX = clamp(h.widgetX, -2000, 4000);
        h.widgetY = clamp(h.widgetY, -2000, 4000);
        h.widgetScalePercent = clamp(h.widgetScalePercent, 1, 200);
    }
}

namespace OME
{
    Settings Config::settings_{};
    bool     Config::usingDefaults_{ false };
    std::filesystem::path Config::sourcePath_{};

    int Config::SchemaVersion() noexcept
    {
        return kSettingsSchemaVersion;
    }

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

        std::vector<std::filesystem::path> candidates;
        if (const auto user = Directory()) {
            candidates.push_back(*user / "settings.json");
            candidates.push_back(*user / "settings.json.bak");
        }
        if (const auto data = DataDirectory()) {
            candidates.push_back(*data / "settings.json");
            candidates.push_back(*data / "settings.json.bak");
        }

        std::filesystem::path path;
        json root;
        bool found = false;
        for (const auto& candidate : candidates) {
            if (!std::filesystem::exists(candidate)) {
                continue;
            }
            if (readSettingsFile(candidate, root)) {
                path = candidate;
                found = true;
                break;
            }
            SKSE::log::warn(
                "OME: invalid settings file {}; trying next",
                candidate.string());
        }
        if (!found) {
            SKSE::log::warn(
                "OME: no valid settings.json found; using built-in defaults");
            applyMcmBridge(loaded);
            sanitizeSettings(loaded);
            settings_ = loaded;
            usingDefaults_ = true;
            sourcePath_.clear();
            return;
        }

        const int schemaVersion = root.value("schemaVersion", 1);
        if (schemaVersion > kSettingsSchemaVersion) {
            SKSE::log::warn(
                "OME: settings schema v{} is newer than v{}; loading known fields",
                schemaVersion, kSettingsSchemaVersion);
        } else if (schemaVersion < kSettingsSchemaVersion) {
            SKSE::log::info("OME: migrating settings schema v{} -> v{}",
                schemaVersion, kSettingsSchemaVersion);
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
        loaded.production.semenBaseCapacityUnits =
            readValue(production, "semenBaseCapacityUnits", loaded.production.semenBaseCapacityUnits);
        loaded.production.semenRateEqualsCapacity =
            readValue(production, "semenRateEqualsCapacity", loaded.production.semenRateEqualsCapacity);
        loaded.production.semenLimitGainUnitsPerLiterProduced =
            readValue(production, "semenLimitGainUnitsPerLiterProduced",
                loaded.production.semenLimitGainUnitsPerLiterProduced);
        loaded.production.futaProductionMultiplier =
            readValue(production, "futaProductionMultiplier",
                loaded.production.futaProductionMultiplier);
        loaded.production.initialMilkMaidPercent = readValue(production, "initialMilkMaidPercent", loaded.production.initialMilkMaidPercent);
        loaded.production.initialMilkMaidSkipProtected = readValue(production, "initialMilkMaidSkipProtected", loaded.production.initialMilkMaidSkipProtected);
        loaded.production.npcUpdateIntervalHours = readValue(production, "npcUpdateIntervalHours", loaded.production.npcUpdateIntervalHours);
        loaded.production.npcCatchupMaxPerTick = readValue(production, "npcCatchupMaxPerTick", loaded.production.npcCatchupMaxPerTick);
        loaded.production.readyMilkPercent = (std::clamp)(
            readValue(production, "readyMilkPercent", loaded.production.readyMilkPercent), 0, 100);
        loaded.production.readySemenPercent = (std::clamp)(
            readValue(production, "readySemenPercent", loaded.production.readySemenPercent), 0, 100);
        loaded.production.consumptionThresholdPercent = readValue(production, "consumptionThresholdPercent", loaded.production.consumptionThresholdPercent);
        loaded.production.consumptionWindowHours = readValue(production, "consumptionWindowHours", loaded.production.consumptionWindowHours);
        loaded.production.pregnancyConsumptionThresholdPercent = readValue(production, "pregnancyConsumptionThresholdPercent", loaded.production.pregnancyConsumptionThresholdPercent);
        loaded.production.slowdownStartPercent = readValue(production, "slowdownStartPercent", loaded.production.slowdownStartPercent);
        loaded.production.slowdownPercentPerExtraPercent = readValue(production, "slowdownPercentPerExtraPercent", loaded.production.slowdownPercentPerExtraPercent);
        loaded.production.slowdownCapPercent = readValue(production, "slowdownCapPercent", loaded.production.slowdownCapPercent);
        loaded.production.discomfortEnabled = readValue(production, "discomfortEnabled", loaded.production.discomfortEnabled);
        loaded.production.discomfortDefensePercent = readValue(production, "discomfortDefensePercent", loaded.production.discomfortDefensePercent);
        loaded.production.discomfortHealthPercent = readValue(production, "discomfortHealthPercent", loaded.production.discomfortHealthPercent);
        loaded.production.discomfortArousalPerMinute = readValue(production, "discomfortArousalPerMinute", loaded.production.discomfortArousalPerMinute);
        loaded.production.discomfortUsesSemen = readValue(production, "discomfortUsesSemen", loaded.production.discomfortUsesSemen);
        loaded.production.weightKgPerLiter = readValue(production, "weightKgPerLiter", loaded.production.weightKgPerLiter);
        loaded.production.denseUnlockLiters = readValue(production, "denseUnlockLiters", loaded.production.denseUnlockLiters);
        loaded.production.denseChanceAtUnlockPercent = readValue(production, "denseChanceAtUnlockPercent", loaded.production.denseChanceAtUnlockPercent);
        loaded.production.denseChancePerLiterPercent = readValue(production, "denseChancePerLiterPercent", loaded.production.denseChancePerLiterPercent);
        loaded.production.denseChanceMaxPercent = readValue(production, "denseChanceMaxPercent", loaded.production.denseChanceMaxPercent);
        loaded.production.milkSelfCancelKey = readValue(production, "milkSelfCancelKey", loaded.production.milkSelfCancelKey);
        loaded.production.pregnancyProductionMultiplier = readValue(production, "pregnancyProductionMultiplier", loaded.production.pregnancyProductionMultiplier);
        loaded.production.pregnancyProductionBonusMultiplier = readValue(production, "pregnancyProductionBonusMultiplier", loaded.production.pregnancyProductionBonusMultiplier);
        loaded.production.pregnancyLimitGrowth = readValue(production, "pregnancyLimitGrowth", loaded.production.pregnancyLimitGrowth);
        loaded.production.morphMax = readValue(production, "morphMax", loaded.production.morphMax);
        loaded.production.morphMax = (std::clamp)(loaded.production.morphMax, 0.0, 5.0);
        loaded.production.milkVfxEnabled = readValue(production, "milkVfxEnabled", loaded.production.milkVfxEnabled);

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

        const auto quality = root.value("quality", json::object());
        loaded.quality.baseMultiplier = (std::clamp)(
            readValue(quality, "baseMultiplier", loaded.quality.baseMultiplier), 0.1, 5.0);
        loaded.quality.perLiter = (std::clamp)(
            readValue(quality, "perLiter", loaded.quality.perLiter), 0.0, 1.0);
        loaded.quality.maxMultiplier = (std::clamp)(
            readValue(quality, "maxMultiplier", loaded.quality.maxMultiplier),
            loaded.quality.baseMultiplier, 5.0);
        loaded.quality.affectsPotency = readValue(quality, "affectsPotency", loaded.quality.affectsPotency);
        loaded.quality.affectsPrice = readValue(quality, "affectsPrice", loaded.quality.affectsPrice);
        if (const auto tiers = quality.find("tierLiters");
            tiers != quality.end() && tiers->is_array()) {
            const auto count = std::min<std::size_t>(loaded.quality.tierLiters.size(), tiers->size());
            for (std::size_t i = 0; i < count; ++i) {
                try {
                    loaded.quality.tierLiters[i] = (std::clamp)((*tiers)[i].get<int>(), 0, 1000000);
                } catch (const json::exception&) {
                    // Keep the compiled default for this tier threshold.
                }
            }
        }
        std::sort(loaded.quality.tierLiters.begin(), loaded.quality.tierLiters.end());

        const auto bloodline = root.value("bloodline", json::object());
        loaded.bloodline.milkBaseLiters = (std::clamp)(readValue(bloodline,
            "milkBaseLiters", loaded.bloodline.milkBaseLiters), 0.1, 1000.0);
        loaded.bloodline.semenBaseLiters = (std::clamp)(readValue(bloodline,
            "semenBaseLiters", loaded.bloodline.semenBaseLiters), 0.1, 1000.0);
        loaded.bloodline.growthPercent = (std::clamp)(readValue(bloodline,
            "growthPercent", loaded.bloodline.growthPercent), 0.0, 100.0);
        loaded.bloodline.qualityWeight = (std::clamp)(readValue(bloodline,
            "qualityWeight", loaded.bloodline.qualityWeight), 0.0, 2.0);
        loaded.bloodline.denseMultiplier = (std::clamp)(readValue(bloodline,
            "denseMultiplier", loaded.bloodline.denseMultiplier), 1.0, 3.0);
        loaded.bloodline.npcCostMultiplier = (std::clamp)(readValue(bloodline,
            "npcCostMultiplier", loaded.bloodline.npcCostMultiplier), 0.1, 10.0);
        loaded.bloodline.npcProductionProgressPerLiter =
            (std::clamp)(readValue(bloodline,
                "npcProductionProgressPerLiter",
                loaded.bloodline.npcProductionProgressPerLiter), 0.0, 10.0);
        loaded.bloodline.npcSaleProgressPerLiter =
            (std::clamp)(readValue(bloodline,
                "npcSaleProgressPerLiter",
                loaded.bloodline.npcSaleProgressPerLiter), 0.0, 10.0);
        loaded.bloodline.npcSaleProgressPerGold =
            (std::clamp)(readValue(bloodline,
                "npcSaleProgressPerGold",
                loaded.bloodline.npcSaleProgressPerGold), 0.0, 10.0);

        const auto economy = root.value("economy", json::object());
        loaded.economy.npcSaleThresholdPercent = (std::clamp)(
            readValue(economy, "npcSaleThresholdPercent", loaded.economy.npcSaleThresholdPercent), 0, 100);
        loaded.economy.npcSaleFractionOfFullness = (std::clamp)(
            readValue(economy, "npcSaleFractionOfFullness", loaded.economy.npcSaleFractionOfFullness), 0.0, 1.0);
        loaded.economy.npcSaleCooldownHours = (std::max)(0, readValue(economy, "npcSaleCooldownHours", loaded.economy.npcSaleCooldownHours));
        loaded.economy.npcSaleLitersPerExtraJar = (std::clamp)(
            readValue(economy, "npcSaleLitersPerExtraJar",
                loaded.economy.npcSaleLitersPerExtraJar), 0.1, 100.0);
        loaded.economy.npcSaleSkillBonusPercent = (std::clamp)(
            readValue(economy, "npcSaleSkillBonusPercent",
                loaded.economy.npcSaleSkillBonusPercent), 0.0, 200.0);
        loaded.economy.npcSaleSkillFloorPercent = (std::clamp)(
            readValue(economy, "npcSaleSkillFloorPercent",
                loaded.economy.npcSaleSkillFloorPercent), 0.0, 100.0);
        loaded.economy.npcSaleVolumeVariancePercent = (std::clamp)(
            readValue(economy, "npcSaleVolumeVariancePercent",
                loaded.economy.npcSaleVolumeVariancePercent), 0.0, 90.0);
        loaded.economy.npcSemenSaleThresholdPercent = (std::clamp)(
            readValue(economy, "npcSemenSaleThresholdPercent", loaded.economy.npcSemenSaleThresholdPercent), 0, 100);
        loaded.economy.npcSemenSaleFractionOfFullness = (std::clamp)(
            readValue(economy, "npcSemenSaleFractionOfFullness", loaded.economy.npcSemenSaleFractionOfFullness), 0.0, 1.0);
        loaded.economy.npcSemenSaleCooldownHours = (std::max)(0,
            readValue(economy, "npcSemenSaleCooldownHours", loaded.economy.npcSemenSaleCooldownHours));
        loaded.economy.npcSaleRadius = (std::max)(0.0, readValue(economy, "npcSaleRadius", loaded.economy.npcSaleRadius));
        loaded.economy.cutTalkCooldownHours = (std::max)(0,
            readValue(economy, "cutTalkCooldownHours", loaded.economy.cutTalkCooldownHours));
        loaded.economy.npcPurchaseBaseChancePercent = (std::clamp)(
            readValue(economy, "npcPurchaseBaseChancePercent", loaded.economy.npcPurchaseBaseChancePercent), 0, 100);
        loaded.economy.npcPurchaseVendorSkillScale = (std::max)(0.0,
            readValue(economy, "npcPurchaseVendorSkillScale", loaded.economy.npcPurchaseVendorSkillScale));
        loaded.economy.npcPurchasePlayerSpeechScale = (std::max)(0.0,
            readValue(economy, "npcPurchasePlayerSpeechScale", loaded.economy.npcPurchasePlayerSpeechScale));
        loaded.economy.npcPurchaseTrendRangePercent = (std::clamp)(
            readValue(economy, "npcPurchaseTrendRangePercent", loaded.economy.npcPurchaseTrendRangePercent), 0.0, 100.0);
        loaded.economy.npcPurchaseTrendPeriodHours = (std::max)(1,
            readValue(economy, "npcPurchaseTrendPeriodHours", loaded.economy.npcPurchaseTrendPeriodHours));
        loaded.economy.npcPurchaseQualityBonusPerTier = (std::max)(0.0,
            readValue(economy, "npcPurchaseQualityBonusPerTier", loaded.economy.npcPurchaseQualityBonusPerTier));
        loaded.economy.npcPurchaseFailCooldownHours = (std::max)(0,
            readValue(economy, "npcPurchaseFailCooldownHours", loaded.economy.npcPurchaseFailCooldownHours));
        loaded.economy.npcVendorSkillGainPerSale = (std::max)(0.0,
            readValue(economy, "npcVendorSkillGainPerSale", loaded.economy.npcVendorSkillGainPerSale));
        loaded.economy.npcVendorSkillMax = (std::clamp)(
            readValue(economy, "npcVendorSkillMax", loaded.economy.npcVendorSkillMax), 1, 100);
        loaded.economy.marketSaturationEnabled = readValue(economy,
            "marketSaturationEnabled", loaded.economy.marketSaturationEnabled);
        loaded.economy.marketSaturationPenaltyPerLiterPercent = (std::clamp)(
            readValue(economy, "marketSaturationPenaltyPerLiterPercent",
                loaded.economy.marketSaturationPenaltyPerLiterPercent),
            0.0, 10.0);
        loaded.economy.marketSaturationMaxPenaltyPercent = (std::clamp)(
            readValue(economy, "marketSaturationMaxPenaltyPercent",
                loaded.economy.marketSaturationMaxPenaltyPercent),
            0.0, 100.0);
        loaded.economy.marketSaturationRecoveryHours = (std::clamp)(
            readValue(economy, "marketSaturationRecoveryHours",
                loaded.economy.marketSaturationRecoveryHours),
            0.0, 8760.0);
        loaded.economy.vendorPriceAlchemist = (std::max)(0.0,
            readValue(economy, "vendorPriceAlchemist", loaded.economy.vendorPriceAlchemist));
        loaded.economy.vendorPriceInnkeeper = (std::max)(0.0,
            readValue(economy, "vendorPriceInnkeeper", loaded.economy.vendorPriceInnkeeper));
        loaded.economy.vendorPriceFood = (std::max)(0.0,
            readValue(economy, "vendorPriceFood", loaded.economy.vendorPriceFood));
        loaded.economy.vendorPriceGeneral = (std::max)(0.0,
            readValue(economy, "vendorPriceGeneral", loaded.economy.vendorPriceGeneral));
        loaded.economy.vendorPriceFletcher = (std::max)(0.0,
            readValue(economy, "vendorPriceFletcher", loaded.economy.vendorPriceFletcher));
        loaded.economy.vendorPriceTailor = (std::max)(0.0,
            readValue(economy, "vendorPriceTailor", loaded.economy.vendorPriceTailor));
        loaded.economy.vendorPriceBlacksmith = (std::max)(0.0,
            readValue(economy, "vendorPriceBlacksmith", loaded.economy.vendorPriceBlacksmith));
        loaded.economy.vendorPriceCaravan = (std::max)(0.0,
            readValue(economy, "vendorPriceCaravan", loaded.economy.vendorPriceCaravan));
        loaded.economy.workTalkCooldownHours = (std::max)(0,
            readValue(economy, "workTalkCooldownHours", loaded.economy.workTalkCooldownHours));
        loaded.economy.scoldRefusalReduction = (std::clamp)(
            readValue(economy, "scoldRefusalReduction", loaded.economy.scoldRefusalReduction), 0.0, 1.0);
        loaded.economy.scoldVendorSkillLoss = (std::max)(0.0,
            readValue(economy, "scoldVendorSkillLoss", loaded.economy.scoldVendorSkillLoss));
        loaded.economy.rewardRefusalReduction = (std::clamp)(
            readValue(economy, "rewardRefusalReduction", loaded.economy.rewardRefusalReduction), 0.0, 1.0);
        loaded.economy.rewardVendorSkillGain = (std::max)(0.0,
            readValue(economy, "rewardVendorSkillGain", loaded.economy.rewardVendorSkillGain));
        loaded.economy.rewardGoldCost = (std::max)(0,
            readValue(economy, "rewardGoldCost", loaded.economy.rewardGoldCost));
        loaded.economy.fullnessReductionPerLiter = readValue(economy, "fullnessReductionPerLiter", loaded.economy.fullnessReductionPerLiter);
        loaded.economy.playerSaleUsesInventoryItem = readValue(economy, "playerSaleUsesInventoryItem", loaded.economy.playerSaleUsesInventoryItem);
        loaded.economy.playerSaleUsesDialog = readValue(economy, "playerSaleUsesDialog", loaded.economy.playerSaleUsesDialog);
        loaded.economy.exoticBuyersIncludeBeasts = readValue(economy, "exoticBuyersIncludeBeasts", loaded.economy.exoticBuyersIncludeBeasts);
        loaded.economy.exoticBuyersIncludeModRaces = readValue(economy, "exoticBuyersIncludeModRaces", loaded.economy.exoticBuyersIncludeModRaces);
        loaded.economy.conversionBonusBasePercent = readValue(economy, "conversionBonusBasePercent",
            readValue(economy, "addictionBonusBasePercent", loaded.economy.conversionBonusBasePercent));
        loaded.economy.conversionBonusLinear = readValue(economy, "conversionBonusLinear",
            readValue(economy, "addictionBonusLinear", loaded.economy.conversionBonusLinear));
        loaded.economy.addictionSaleBonusPercent = (std::clamp)(
            readValue(economy, "addictionSaleBonusPercent", loaded.economy.addictionSaleBonusPercent), 0.0, 100.0);
        loaded.economy.addictionLitersPerLevel = readValue(economy, "addictionLitersPerLevel", loaded.economy.addictionLitersPerLevel);
        loaded.economy.fhuBoostPerUnit = readValue(economy, "fhuBoostPerUnit", loaded.economy.fhuBoostPerUnit);
        loaded.economy.fhuMaxBoostPercent = (std::clamp)(
            readValue(economy, "fhuMaxBoostPercent", loaded.economy.fhuMaxBoostPercent), 0.0, 500.0);
        loaded.economy.ostimSemenJarExtraction = readValue(economy, "ostimSemenJarExtraction", loaded.economy.ostimSemenJarExtraction);
        loaded.economy.ostimBaseDoseUnits = readValue(economy, "ostimBaseDoseUnits", loaded.economy.ostimBaseDoseUnits);
        loaded.economy.ostimSpeedScalePerLevel = readValue(economy, "ostimSpeedScalePerLevel", loaded.economy.ostimSpeedScalePerLevel);
        loaded.economy.ostimOrgasmBonusUnits = readValue(economy, "ostimOrgasmBonusUnits", loaded.economy.ostimOrgasmBonusUnits);
        loaded.economy.ostimSceneCooldownMs = readValue(economy, "ostimSceneCooldownMs", loaded.economy.ostimSceneCooldownMs);
        loaded.economy.ostimMinIntervalMs = readValue(economy, "ostimMinIntervalMs", loaded.economy.ostimMinIntervalMs);
        loaded.economy.ostimOrgasmCooldownMs = readValue(economy, "ostimOrgasmCooldownMs", loaded.economy.ostimOrgasmCooldownMs);
        loaded.economy.jarLitersPerJar = readValue(economy, "jarLitersPerJar", loaded.economy.jarLitersPerJar);
        readFluids(economy, loaded);

        const auto extraction = root.value("extraction", json::object());
        loaded.extraction.armorAutoEnabled = readValue(
            extraction, "armorAutoEnabled",
            loaded.extraction.armorAutoEnabled);
        loaded.extraction.armorIntervalHours = readValue(
            extraction, "armorIntervalHours",
            loaded.extraction.armorIntervalHours);
        loaded.extraction.armorUnitsPerTick = readValue(
            extraction, "armorUnitsPerTick",
            loaded.extraction.armorUnitsPerTick);
        loaded.extraction.milkKeywords = readStringArray(
            extraction, "milkKeywords", loaded.extraction.milkKeywords);
        loaded.extraction.semenKeywords = readStringArray(
            extraction, "semenKeywords", loaded.extraction.semenKeywords);

        const auto controller = root.value("controller", json::object());
        loaded.controller.enabled = readValue(
            controller, "enabled", loaded.controller.enabled);
        loaded.controller.modifierButton = readValue(
            controller, "modifierButton", loaded.controller.modifierButton);
        loaded.controller.milkSelfButton = readValue(
            controller, "milkSelfButton", loaded.controller.milkSelfButton);
        loaded.controller.extractButton = readValue(
            controller, "extractButton", loaded.controller.extractButton);
        loaded.controller.sellButton = readValue(
            controller, "sellButton", loaded.controller.sellButton);
        loaded.controller.manageButton = readValue(
            controller, "manageButton", loaded.controller.manageButton);
        loaded.controller.extractUnits = readValue(
            controller, "extractUnits", loaded.controller.extractUnits);
        loaded.controller.extractSemen = readValue(
            controller, "extractSemen", loaded.controller.extractSemen);

        const auto dialogue = root.value("dialogue", json::object());
        loaded.dialogue.milkBaseChancePercent = readValue(dialogue, "milkBaseChancePercent", loaded.dialogue.milkBaseChancePercent);
        loaded.dialogue.milkSpeechScale = readValue(dialogue, "milkSpeechScale", loaded.dialogue.milkSpeechScale);
        loaded.dialogue.milkFullnessBonusPercent = readValue(dialogue, "milkFullnessBonusPercent", loaded.dialogue.milkFullnessBonusPercent);
        loaded.dialogue.milkFailCooldownHours = readValue(dialogue, "milkFailCooldownHours", loaded.dialogue.milkFailCooldownHours);
        loaded.dialogue.saleBaseChancePercent = readValue(dialogue, "saleBaseChancePercent", loaded.dialogue.saleBaseChancePercent);
        loaded.dialogue.saleSpeechScale = readValue(dialogue, "saleSpeechScale", loaded.dialogue.saleSpeechScale);
        loaded.dialogue.saleFailCooldownHours = readValue(dialogue, "saleFailCooldownHours", loaded.dialogue.saleFailCooldownHours);
        loaded.dialogue.denseBaseChancePercent = readValue(dialogue, "denseBaseChancePercent", loaded.dialogue.denseBaseChancePercent);
        loaded.dialogue.denseSpeechScale = readValue(dialogue, "denseSpeechScale", loaded.dialogue.denseSpeechScale);
        loaded.dialogue.denseFailCooldownHours = readValue(dialogue, "denseFailCooldownHours", loaded.dialogue.denseFailCooldownHours);
        loaded.dialogue.forceFailAggressiveChancePercent = (std::clamp)(
            readValue(dialogue, "forceFailAggressiveChancePercent",
                loaded.dialogue.forceFailAggressiveChancePercent), 0, 100);
        loaded.dialogue.speechValue = readValue(dialogue, "speechValue", loaded.dialogue.speechValue);
        loaded.dialogue.npcOfferPlayerEnabled = readValue(dialogue, "npcOfferPlayerEnabled", loaded.dialogue.npcOfferPlayerEnabled);
        loaded.dialogue.npcOfferPlayerIntervalHours = (std::max)(0.0,
            readValue(dialogue, "npcOfferPlayerIntervalHours", loaded.dialogue.npcOfferPlayerIntervalHours));
        loaded.dialogue.npcOfferPlayerRadius = (std::max)(0.0,
            readValue(dialogue, "npcOfferPlayerRadius", loaded.dialogue.npcOfferPlayerRadius));
        loaded.dialogue.npcOfferPlayerMinFullnessPercent = (std::clamp)(
            readValue(dialogue, "npcOfferPlayerMinFullnessPercent", loaded.dialogue.npcOfferPlayerMinFullnessPercent), 0, 100);
        loaded.dialogue.npcOfferPlayerUnits = (std::max)(0.0,
            readValue(dialogue, "npcOfferPlayerUnits", loaded.dialogue.npcOfferPlayerUnits));
        loaded.dialogue.npcOfferPlayerSemenEnabled = readValue(dialogue, "npcOfferPlayerSemenEnabled", loaded.dialogue.npcOfferPlayerSemenEnabled);
        loaded.dialogue.npcOfferPlayerSemenMinFullnessPercent = (std::clamp)(
            readValue(dialogue, "npcOfferPlayerSemenMinFullnessPercent", loaded.dialogue.npcOfferPlayerSemenMinFullnessPercent), 0, 100);
        loaded.dialogue.npcOfferPlayerSemenUnits = (std::max)(0.0,
            readValue(dialogue, "npcOfferPlayerSemenUnits", loaded.dialogue.npcOfferPlayerSemenUnits));
        loaded.dialogue.consentEnabled = readValue(dialogue,
            "consentEnabled", loaded.dialogue.consentEnabled);
        loaded.dialogue.consentCombatBlock = readValue(dialogue,
            "consentCombatBlock", loaded.dialogue.consentCombatBlock);
        loaded.dialogue.consentRelationshipEnabled = readValue(dialogue,
            "consentRelationshipEnabled", loaded.dialogue.consentRelationshipEnabled);
        loaded.dialogue.consentRecentMilkingHours = (std::clamp)(
            readValue(dialogue, "consentRecentMilkingHours",
                loaded.dialogue.consentRecentMilkingHours), 0.0, 168.0);
        loaded.dialogue.consentRecentMilkingPenaltyPercent = (std::clamp)(
            readValue(dialogue, "consentRecentMilkingPenaltyPercent",
                loaded.dialogue.consentRecentMilkingPenaltyPercent), 0.0, 100.0);
        loaded.dialogue.consentArousalBonusPercent = (std::clamp)(
            readValue(dialogue, "consentArousalBonusPercent",
                loaded.dialogue.consentArousalBonusPercent), 0.0, 100.0);
        loaded.dialogue.consentArousalThresholdPercent = (std::clamp)(
            readValue(dialogue, "consentArousalThresholdPercent",
                loaded.dialogue.consentArousalThresholdPercent), 0, 100);

        const auto addiction = root.value("addiction", json::object());
        loaded.addiction.gainMultiplier = (std::max)(0.0,
            readValue(addiction, "gainMultiplier", loaded.addiction.gainMultiplier));
        loaded.addiction.decayPercentPerDay = (std::clamp)(
            readValue(addiction, "decayPercentPerDay", loaded.addiction.decayPercentPerDay), 0.0, 100.0);
        loaded.addiction.playerCompulsionEnabled = readValue(addiction, "playerCompulsionEnabled", loaded.addiction.playerCompulsionEnabled);
        loaded.addiction.playerCompulsionThresholdPercent = (std::clamp)(
            readValue(addiction, "playerCompulsionThresholdPercent", loaded.addiction.playerCompulsionThresholdPercent), 0, 100);
        loaded.addiction.playerCompulsionDoseUnits = (std::max)(0.0,
            readValue(addiction, "playerCompulsionDoseUnits", loaded.addiction.playerCompulsionDoseUnits));
        loaded.addiction.withdrawalEnabled = readValue(addiction,
            "withdrawalEnabled", loaded.addiction.withdrawalEnabled);
        loaded.addiction.withdrawalThresholdPercent = (std::clamp)(
            readValue(addiction, "withdrawalThresholdPercent",
                loaded.addiction.withdrawalThresholdPercent), 0, 100);
        loaded.addiction.withdrawalAfterHours = (std::clamp)(
            readValue(addiction, "withdrawalAfterHours",
                loaded.addiction.withdrawalAfterHours), 0.0, 8760.0);
        loaded.addiction.withdrawalSpeechPenalty = (std::clamp)(
            readValue(addiction, "withdrawalSpeechPenalty",
                loaded.addiction.withdrawalSpeechPenalty), 0.0, 100.0);
        loaded.addiction.withdrawalSalePenaltyPercent = (std::clamp)(
            readValue(addiction, "withdrawalSalePenaltyPercent",
                loaded.addiction.withdrawalSalePenaltyPercent), 0.0, 100.0);
        loaded.addiction.withdrawalNoticeHours = (std::clamp)(
            readValue(addiction, "withdrawalNoticeHours",
                loaded.addiction.withdrawalNoticeHours), 0.0, 720.0);

        const auto integrations = root.value("integrations", json::object());
        loaded.integrations.ostimMinVersion = readValue(integrations, "ostimMinVersion", loaded.integrations.ostimMinVersion);
        loaded.integrations.ostimNoFurniture = readValue(integrations, "ostimNoFurniture", loaded.integrations.ostimNoFurniture);
        loaded.integrations.ostimNoAutoMode = readValue(integrations, "ostimNoAutoMode", loaded.integrations.ostimNoAutoMode);
        loaded.integrations.fhuPollSeconds = (std::clamp)(
            readValue(integrations, "fhuPollSeconds", loaded.integrations.fhuPollSeconds), 2, 300);
        loaded.integrations.optionalPlugins = readStringArray(integrations, "optionalPlugins", loaded.integrations.optionalPlugins);

        const auto persistence = root.value("persistence", json::object());
        loaded.persistence.immediateWrites = readValue(persistence, "immediateWrites", loaded.persistence.immediateWrites);

        const auto portraits = root.value("portraits", json::object());
        loaded.portraits.renderWithMrf = readValue(
            portraits, "renderWithMrf", loaded.portraits.renderWithMrf);
        loaded.portraits.resolution = (std::clamp)(
            readValue(portraits, "resolution", loaded.portraits.resolution),
            128, 512);
        loaded.portraits.resolution =
            loaded.portraits.resolution >= 384 ? 512 : 256;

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
        loaded.hud.showConversionBar = readValue(hud, "showConversionBar",
            readValue(hud, "showAddictionBar", loaded.hud.showConversionBar));
        loaded.hud.widgetX = readValue(hud, "widgetX", loaded.hud.widgetX);
        loaded.hud.widgetY = readValue(hud, "widgetY", loaded.hud.widgetY);
        loaded.hud.widgetScalePercent = readValue(hud, "widgetScalePercent", loaded.hud.widgetScalePercent);

        // Schema 2 balance pass: the original defaults made the level-25
        // bloodline gate take roughly 650 in-game days. The new defaults keep
        // the same curve shape but reach the capstone in a normal playthrough.
        if (schemaVersion < 2) {
            if (loaded.bloodline.growthPercent == 20.0) {
                loaded.bloodline.growthPercent = 15.0;
            }
            if (loaded.bloodline.npcCostMultiplier == 1.5) {
                loaded.bloodline.npcCostMultiplier = 1.25;
            }
            SKSE::log::info(
                "OME: balance migration: bloodline growth {:.1f}%, NPC cost x{:.2f}",
                loaded.bloodline.growthPercent,
                loaded.bloodline.npcCostMultiplier);
        }
        // Schema 3 balance pass: capacity used to grow 5 units per produced
        // litre, which snowballed to ~57 L/day at level 25. 1.58 keeps the
        // initial base and lands the level-25 base capacity near 20 L.
        if (schemaVersion < 3) {
            if (loaded.production.limitGainUnitsPerLiterProduced == 5.0) {
                loaded.production.limitGainUnitsPerLiterProduced = 1.58;
            }
            if (loaded.production.semenLimitGainUnitsPerLiterProduced == 5.0) {
                loaded.production.semenLimitGainUnitsPerLiterProduced = 1.58;
            }
            SKSE::log::info(
                "OME: balance migration: capacity gain {:.2f} u/L (milk), {:.2f} u/L (semen)",
                loaded.production.limitGainUnitsPerLiterProduced,
                loaded.production.semenLimitGainUnitsPerLiterProduced);
        }
        // Schema 4: a normal 1 L jar filled the addiction bar in ten days at
        // one jar per day. 15 L per level keeps the 5%/day decay meaningful.
        if (schemaVersion < 4) {
            if (loaded.economy.addictionLitersPerLevel == 10.0) {
                loaded.economy.addictionLitersPerLevel = 15.0;
            }
            SKSE::log::info(
                "OME: balance migration: addiction {:.1f} L per level",
                loaded.economy.addictionLitersPerLevel);
        }
        // Schema 5: keep the initial 300-unit base, but scale the late game
        // down at level 25. The final target is 20 L, applied by schema 6.
        if (schemaVersion < 5) {
            if (loaded.production.limitGainUnitsPerLiterProduced == 3.0) {
                loaded.production.limitGainUnitsPerLiterProduced = 2.35;
            }
            if (loaded.production.semenLimitGainUnitsPerLiterProduced == 3.0) {
                loaded.production.semenLimitGainUnitsPerLiterProduced = 2.35;
            }
            SKSE::log::info(
                "OME: balance migration: capacity gain {:.2f} u/L (milk), {:.2f} u/L (semen)",
                loaded.production.limitGainUnitsPerLiterProduced,
                loaded.production.semenLimitGainUnitsPerLiterProduced);
        }
        // Schema 6: level-25 base capacity target is ~20 L. With the current
        // bloodline curve (~1,080 L produced by level 25) 1.58 u/L gives
        // 300 + 1,080 * 1.58 ~= 2,006 units.
        if (schemaVersion < 6) {
            if (loaded.production.limitGainUnitsPerLiterProduced == 2.35) {
                loaded.production.limitGainUnitsPerLiterProduced = 1.58;
            }
            if (loaded.production.semenLimitGainUnitsPerLiterProduced == 2.35) {
                loaded.production.semenLimitGainUnitsPerLiterProduced = 1.58;
            }
            SKSE::log::info(
                "OME: balance migration: capacity gain {:.2f} u/L (milk), {:.2f} u/L (semen)",
                loaded.production.limitGainUnitsPerLiterProduced,
                loaded.production.semenLimitGainUnitsPerLiterProduced);
        }
        // Schema 7: futas fill both reserves, so every stream is scaled to keep
        // their combined litres in line with a single-fluid producer.
        if (schemaVersion < 7) {
            SKSE::log::info(
                "OME: balance migration: futa production x{:.2f}",
                loaded.production.futaProductionMultiplier);
        }
        // Schema 8: align Perfect with the quality multiplier cap and repair
        // files that were bumped to schema 7 without the schema-2 bloodline
        // migration (their defaults were still 20%/1.5).
        if (schemaVersion < 8) {
            const std::array<int, 4> oldTiers{ 5, 15, 30, 50 };
            if (loaded.quality.tierLiters == oldTiers) {
                loaded.quality.tierLiters = { 5, 15, 50, 150 };
            }
            if (loaded.bloodline.growthPercent == 20.0) {
                loaded.bloodline.growthPercent = 15.0;
            }
            if (loaded.bloodline.npcCostMultiplier == 1.5) {
                loaded.bloodline.npcCostMultiplier = 1.25;
            }
            SKSE::log::info(
                "OME: balance migration: quality tiers {}/{}/{}/{}, bloodline growth {:.1f}%, NPC cost x{:.2f}",
                loaded.quality.tierLiters[0], loaded.quality.tierLiters[1],
                loaded.quality.tierLiters[2], loaded.quality.tierLiters[3],
                loaded.bloodline.growthPercent,
                loaded.bloodline.npcCostMultiplier);
        }
        // Schema 9: intermediate saturation step (0.25 -> 0.35).
        if (schemaVersion < 9) {
            if (loaded.economy.marketSaturationPenaltyPerLiterPercent == 0.25) {
                loaded.economy.marketSaturationPenaltyPerLiterPercent = 0.35;
            }
            SKSE::log::info(
                "OME: balance migration: market saturation {:.2f}%/L",
                loaded.economy.marketSaturationPenaltyPerLiterPercent);
        }
        // Schema 10: final per-litre penalty. Recovery stays at 168 h; the
        // cap was still 35% here and is raised by schema 11.
        if (schemaVersion < 10) {
            if (loaded.economy.marketSaturationPenaltyPerLiterPercent == 0.35) {
                loaded.economy.marketSaturationPenaltyPerLiterPercent = 0.5;
            }
            SKSE::log::info(
                "OME: balance migration: market saturation {:.2f}%/L",
                loaded.economy.marketSaturationPenaltyPerLiterPercent);
        }
        // Schema 11: allow one city to reach a 50% price penalty. At ~20 L/day
        // the 50% cap arrives in ~9 days; with +25% production, in ~6.
        if (schemaVersion < 11) {
            if (loaded.economy.marketSaturationMaxPenaltyPercent == 35.0) {
                loaded.economy.marketSaturationMaxPenaltyPercent = 50.0;
            }
            SKSE::log::info(
                "OME: balance migration: market saturation cap {:.1f}%",
                loaded.economy.marketSaturationMaxPenaltyPercent);
        }
        // Schema 12: 0.7%/L reaches the 50% cap at ~20 L/day in exactly 5 days
        // with the 168 h recovery unchanged.
        if (schemaVersion < 12) {
            if (loaded.economy.marketSaturationPenaltyPerLiterPercent == 0.5) {
                loaded.economy.marketSaturationPenaltyPerLiterPercent = 0.7;
            }
            SKSE::log::info(
                "OME: balance migration: market saturation {:.2f}%/L",
                loaded.economy.marketSaturationPenaltyPerLiterPercent);
        }
        // Schema 14: NPC sale size scales with capacity: one extra jar per
        // 5 L of capacity (20 L -> 4 jars), minimum one.
        if (schemaVersion < 14) {
            SKSE::log::info(
                "OME: balance migration: NPC sale step {:.1f} L/jar",
                loaded.economy.npcSaleLitersPerExtraJar);
        }
        // Schema 15: 2 h between NPC sales. With 4 jars/sale at 20 L the old
        // 6 h cap could only move 16 L/day; refill now limits sales instead.
        if (schemaVersion < 15) {
            if (loaded.economy.npcSaleCooldownHours == 6) {
                loaded.economy.npcSaleCooldownHours = 2;
            }
            if (loaded.economy.npcSemenSaleCooldownHours == 6) {
                loaded.economy.npcSemenSaleCooldownHours = 2;
            }
            SKSE::log::info(
                "OME: balance migration: NPC sale cooldown {} h milk / {} h semen",
                loaded.economy.npcSaleCooldownHours,
                loaded.economy.npcSemenSaleCooldownHours);
        }
        // Schema 16: 1 h between sales. At high production multipliers the 2 h
        // cooldown could become the bottleneck; with 1 h, refill/threshold and
        // purchase chance decide throughput instead of accumulation.
        if (schemaVersion < 16) {
            if (loaded.economy.npcSaleCooldownHours == 2) {
                loaded.economy.npcSaleCooldownHours = 1;
            }
            if (loaded.economy.npcSemenSaleCooldownHours == 2) {
                loaded.economy.npcSemenSaleCooldownHours = 1;
            }
            SKSE::log::info(
                "OME: balance migration: NPC sale cooldown {} h milk / {} h semen",
                loaded.economy.npcSaleCooldownHours,
                loaded.economy.npcSemenSaleCooldownHours);
        }
        // Schema 18: unskilled sellers start at a fraction of the capacity
        // base, then scale with vendor skill + quality.
        if (schemaVersion < 18) {
            SKSE::log::info(
                "OME: balance migration: NPC sale skill floor {:.0f}%, bonus {:.0f}%",
                loaded.economy.npcSaleSkillFloorPercent,
                loaded.economy.npcSaleSkillBonusPercent);
        }

        applyMcmBridge(loaded);
        sanitizeSettings(loaded);
        settings_ = loaded;
        usingDefaults_ = false;
        sourcePath_ = path;
        SKSE::log::info("OME: settings loaded from {}", path.string());
    }

    bool Config::Save()
    {
        std::filesystem::path path;
        if (const auto user = Directory()) {
            std::error_code ec;
            std::filesystem::create_directories(*user, ec);
            if (ec) {
                SKSE::log::warn(
                    "OME: cannot create user config directory {}: {}",
                    user->string(), ec.message());
                return false;
            }
            path = *user / "settings.json";
        } else if (const auto data = DataDirectory()) {
            path = *data / "settings.json";
        } else {
            SKSE::log::warn("OME: no configuration directory available for settings.json");
            return false;
        }

        const auto backupPath = path.parent_path() / "settings.json.bak";
        if (std::filesystem::exists(path)) {
            json existing;
            if (readSettingsFile(path, existing)) {
                std::error_code backupEc;
                std::filesystem::copy_file(path, backupPath,
                    std::filesystem::copy_options::overwrite_existing,
                    backupEc);
                if (backupEc) {
                    SKSE::log::warn(
                        "OME: could not back up settings.json: {}",
                        backupEc.message());
                }
            }
        }

        try {
            json root;

            root["schemaVersion"] = kSettingsSchemaVersion;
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
                { "semenBaseCapacityUnits", settings_.production.semenBaseCapacityUnits },
                { "semenRateEqualsCapacity", settings_.production.semenRateEqualsCapacity },
                { "semenLimitGainUnitsPerLiterProduced",
                    settings_.production.semenLimitGainUnitsPerLiterProduced },
                { "futaProductionMultiplier",
                    settings_.production.futaProductionMultiplier },
                { "initialMilkMaidPercent", settings_.production.initialMilkMaidPercent },
                { "initialMilkMaidSkipProtected", settings_.production.initialMilkMaidSkipProtected },
                { "npcUpdateIntervalHours", settings_.production.npcUpdateIntervalHours },
                { "npcCatchupMaxPerTick", settings_.production.npcCatchupMaxPerTick },
                { "readyMilkPercent", settings_.production.readyMilkPercent },
                { "readySemenPercent", settings_.production.readySemenPercent },
                { "consumptionThresholdPercent", settings_.production.consumptionThresholdPercent },
                { "consumptionWindowHours", settings_.production.consumptionWindowHours },
                { "pregnancyConsumptionThresholdPercent", settings_.production.pregnancyConsumptionThresholdPercent },
                { "noticeMilestonesPercent", settings_.production.noticeMilestonesPercent },
                { "slowdownStartPercent", settings_.production.slowdownStartPercent },
                { "slowdownPercentPerExtraPercent", settings_.production.slowdownPercentPerExtraPercent },
                { "slowdownCapPercent", settings_.production.slowdownCapPercent },
                { "discomfortEnabled", settings_.production.discomfortEnabled },
                { "discomfortDefensePercent", settings_.production.discomfortDefensePercent },
                { "discomfortHealthPercent", settings_.production.discomfortHealthPercent },
                { "discomfortArousalPerMinute", settings_.production.discomfortArousalPerMinute },
                { "discomfortUsesSemen", settings_.production.discomfortUsesSemen },
                { "weightKgPerLiter", settings_.production.weightKgPerLiter },
                { "denseUnlockLiters", settings_.production.denseUnlockLiters },
                { "denseChanceAtUnlockPercent", settings_.production.denseChanceAtUnlockPercent },
                { "denseChancePerLiterPercent", settings_.production.denseChancePerLiterPercent },
                { "denseChanceMaxPercent", settings_.production.denseChanceMaxPercent },
                { "milkSelfCancelKey", settings_.production.milkSelfCancelKey },
                { "pregnancyProductionMultiplier", settings_.production.pregnancyProductionMultiplier },
                { "pregnancyProductionBonusMultiplier", settings_.production.pregnancyProductionBonusMultiplier },
                { "pregnancyLimitGrowth", settings_.production.pregnancyLimitGrowth },
                { "morphMax", settings_.production.morphMax },
                { "milkVfxEnabled", settings_.production.milkVfxEnabled }
            };

            root["quality"] = {
                { "baseMultiplier", settings_.quality.baseMultiplier },
                { "perLiter", settings_.quality.perLiter },
                { "maxMultiplier", settings_.quality.maxMultiplier },
                { "tierLiters", settings_.quality.tierLiters },
                { "affectsPotency", settings_.quality.affectsPotency },
                { "affectsPrice", settings_.quality.affectsPrice }
            };

            root["bloodline"] = {
                { "milkBaseLiters", settings_.bloodline.milkBaseLiters },
                { "semenBaseLiters", settings_.bloodline.semenBaseLiters },
                { "growthPercent", settings_.bloodline.growthPercent },
                { "qualityWeight", settings_.bloodline.qualityWeight },
                { "denseMultiplier", settings_.bloodline.denseMultiplier },
                { "npcCostMultiplier", settings_.bloodline.npcCostMultiplier },
                { "npcProductionProgressPerLiter", settings_.bloodline.npcProductionProgressPerLiter },
                { "npcSaleProgressPerLiter", settings_.bloodline.npcSaleProgressPerLiter },
                { "npcSaleProgressPerGold", settings_.bloodline.npcSaleProgressPerGold }
            };

            json economy = {
                { "npcSaleThresholdPercent", settings_.economy.npcSaleThresholdPercent },
                { "npcSaleFractionOfFullness", settings_.economy.npcSaleFractionOfFullness },
                { "npcSaleCooldownHours", settings_.economy.npcSaleCooldownHours },
                { "npcSaleLitersPerExtraJar", settings_.economy.npcSaleLitersPerExtraJar },
                { "npcSaleSkillBonusPercent", settings_.economy.npcSaleSkillBonusPercent },
                { "npcSaleSkillFloorPercent", settings_.economy.npcSaleSkillFloorPercent },
                { "npcSaleVolumeVariancePercent", settings_.economy.npcSaleVolumeVariancePercent },
                { "npcSemenSaleThresholdPercent", settings_.economy.npcSemenSaleThresholdPercent },
                { "npcSemenSaleFractionOfFullness", settings_.economy.npcSemenSaleFractionOfFullness },
                { "npcSemenSaleCooldownHours", settings_.economy.npcSemenSaleCooldownHours },
                { "npcSaleRadius", settings_.economy.npcSaleRadius },
                { "cutTalkCooldownHours", settings_.economy.cutTalkCooldownHours },
                { "npcPurchaseBaseChancePercent", settings_.economy.npcPurchaseBaseChancePercent },
                { "npcPurchaseVendorSkillScale", settings_.economy.npcPurchaseVendorSkillScale },
                { "npcPurchasePlayerSpeechScale", settings_.economy.npcPurchasePlayerSpeechScale },
                { "npcPurchaseTrendRangePercent", settings_.economy.npcPurchaseTrendRangePercent },
                { "npcPurchaseTrendPeriodHours", settings_.economy.npcPurchaseTrendPeriodHours },
                { "npcPurchaseQualityBonusPerTier", settings_.economy.npcPurchaseQualityBonusPerTier },
                { "npcPurchaseFailCooldownHours", settings_.economy.npcPurchaseFailCooldownHours },
                { "npcVendorSkillGainPerSale", settings_.economy.npcVendorSkillGainPerSale },
                { "npcVendorSkillMax", settings_.economy.npcVendorSkillMax },
                { "marketSaturationEnabled", settings_.economy.marketSaturationEnabled },
                { "marketSaturationPenaltyPerLiterPercent", settings_.economy.marketSaturationPenaltyPerLiterPercent },
                { "marketSaturationMaxPenaltyPercent", settings_.economy.marketSaturationMaxPenaltyPercent },
                { "marketSaturationRecoveryHours", settings_.economy.marketSaturationRecoveryHours },
                { "vendorPriceAlchemist", settings_.economy.vendorPriceAlchemist },
                { "vendorPriceInnkeeper", settings_.economy.vendorPriceInnkeeper },
                { "vendorPriceFood", settings_.economy.vendorPriceFood },
                { "vendorPriceGeneral", settings_.economy.vendorPriceGeneral },
                { "vendorPriceFletcher", settings_.economy.vendorPriceFletcher },
                { "vendorPriceTailor", settings_.economy.vendorPriceTailor },
                { "vendorPriceBlacksmith", settings_.economy.vendorPriceBlacksmith },
                { "vendorPriceCaravan", settings_.economy.vendorPriceCaravan },
                { "workTalkCooldownHours", settings_.economy.workTalkCooldownHours },
                { "scoldRefusalReduction", settings_.economy.scoldRefusalReduction },
                { "scoldVendorSkillLoss", settings_.economy.scoldVendorSkillLoss },
                { "rewardRefusalReduction", settings_.economy.rewardRefusalReduction },
                { "rewardVendorSkillGain", settings_.economy.rewardVendorSkillGain },
                { "rewardGoldCost", settings_.economy.rewardGoldCost },
                { "fullnessReductionPerLiter", settings_.economy.fullnessReductionPerLiter },
                { "playerSaleUsesInventoryItem", settings_.economy.playerSaleUsesInventoryItem },
                { "playerSaleUsesDialog", settings_.economy.playerSaleUsesDialog },
                { "exoticBuyersIncludeBeasts", settings_.economy.exoticBuyersIncludeBeasts },
                { "exoticBuyersIncludeModRaces", settings_.economy.exoticBuyersIncludeModRaces },
                { "conversionBonusBasePercent", settings_.economy.conversionBonusBasePercent },
                { "conversionBonusLinear", settings_.economy.conversionBonusLinear },
                { "addictionSaleBonusPercent", settings_.economy.addictionSaleBonusPercent },
                { "addictionLitersPerLevel", settings_.economy.addictionLitersPerLevel },
                { "fhuBoostPerUnit", settings_.economy.fhuBoostPerUnit },
                { "fhuMaxBoostPercent", settings_.economy.fhuMaxBoostPercent },
                { "ostimSemenJarExtraction", settings_.economy.ostimSemenJarExtraction },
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

            root["extraction"] = {
                { "armorAutoEnabled", settings_.extraction.armorAutoEnabled },
                { "armorIntervalHours", settings_.extraction.armorIntervalHours },
                { "armorUnitsPerTick", settings_.extraction.armorUnitsPerTick },
                { "milkKeywords", settings_.extraction.milkKeywords },
                { "semenKeywords", settings_.extraction.semenKeywords }
            };

            root["controller"] = {
                { "enabled", settings_.controller.enabled },
                { "modifierButton", settings_.controller.modifierButton },
                { "milkSelfButton", settings_.controller.milkSelfButton },
                { "extractButton", settings_.controller.extractButton },
                { "sellButton", settings_.controller.sellButton },
                { "manageButton", settings_.controller.manageButton },
                { "extractUnits", settings_.controller.extractUnits },
                { "extractSemen", settings_.controller.extractSemen }
            };

            root["dialogue"] = {
                { "milkBaseChancePercent", settings_.dialogue.milkBaseChancePercent },
                { "milkSpeechScale", settings_.dialogue.milkSpeechScale },
                { "milkFullnessBonusPercent", settings_.dialogue.milkFullnessBonusPercent },
                { "milkFailCooldownHours", settings_.dialogue.milkFailCooldownHours },
                { "saleBaseChancePercent", settings_.dialogue.saleBaseChancePercent },
                { "saleSpeechScale", settings_.dialogue.saleSpeechScale },
                { "saleFailCooldownHours", settings_.dialogue.saleFailCooldownHours },
                { "denseBaseChancePercent", settings_.dialogue.denseBaseChancePercent },
                { "denseSpeechScale", settings_.dialogue.denseSpeechScale },
                { "denseFailCooldownHours", settings_.dialogue.denseFailCooldownHours },
                { "forceFailAggressiveChancePercent", settings_.dialogue.forceFailAggressiveChancePercent },
                { "speechValue", settings_.dialogue.speechValue },
                { "npcOfferPlayerEnabled", settings_.dialogue.npcOfferPlayerEnabled },
                { "npcOfferPlayerIntervalHours", settings_.dialogue.npcOfferPlayerIntervalHours },
                { "npcOfferPlayerRadius", settings_.dialogue.npcOfferPlayerRadius },
                { "npcOfferPlayerMinFullnessPercent", settings_.dialogue.npcOfferPlayerMinFullnessPercent },
                { "npcOfferPlayerUnits", settings_.dialogue.npcOfferPlayerUnits },
                { "npcOfferPlayerSemenEnabled", settings_.dialogue.npcOfferPlayerSemenEnabled },
                { "npcOfferPlayerSemenMinFullnessPercent", settings_.dialogue.npcOfferPlayerSemenMinFullnessPercent },
                { "npcOfferPlayerSemenUnits", settings_.dialogue.npcOfferPlayerSemenUnits },
                { "consentEnabled", settings_.dialogue.consentEnabled },
                { "consentCombatBlock", settings_.dialogue.consentCombatBlock },
                { "consentRelationshipEnabled", settings_.dialogue.consentRelationshipEnabled },
                { "consentRecentMilkingHours", settings_.dialogue.consentRecentMilkingHours },
                { "consentRecentMilkingPenaltyPercent", settings_.dialogue.consentRecentMilkingPenaltyPercent },
                { "consentArousalBonusPercent", settings_.dialogue.consentArousalBonusPercent },
                { "consentArousalThresholdPercent", settings_.dialogue.consentArousalThresholdPercent }
            };

            root["addiction"] = {
                { "gainMultiplier", settings_.addiction.gainMultiplier },
                { "decayPercentPerDay", settings_.addiction.decayPercentPerDay },
                { "playerCompulsionEnabled", settings_.addiction.playerCompulsionEnabled },
                { "playerCompulsionThresholdPercent", settings_.addiction.playerCompulsionThresholdPercent },
                { "playerCompulsionDoseUnits", settings_.addiction.playerCompulsionDoseUnits },
                { "withdrawalEnabled", settings_.addiction.withdrawalEnabled },
                { "withdrawalThresholdPercent", settings_.addiction.withdrawalThresholdPercent },
                { "withdrawalAfterHours", settings_.addiction.withdrawalAfterHours },
                { "withdrawalSpeechPenalty", settings_.addiction.withdrawalSpeechPenalty },
                { "withdrawalSalePenaltyPercent", settings_.addiction.withdrawalSalePenaltyPercent },
                { "withdrawalNoticeHours", settings_.addiction.withdrawalNoticeHours }
            };

            root["integrations"] = {
                { "ostimMinVersion", settings_.integrations.ostimMinVersion },
                { "ostimNoFurniture", settings_.integrations.ostimNoFurniture },
                { "ostimNoAutoMode", settings_.integrations.ostimNoAutoMode },
                { "fhuPollSeconds", settings_.integrations.fhuPollSeconds },
                { "optionalPlugins", settings_.integrations.optionalPlugins }
            };

            root["persistence"] = {
                { "immediateWrites", settings_.persistence.immediateWrites }
            };

            root["portraits"] = {
                { "renderWithMrf", settings_.portraits.renderWithMrf },
                { "resolution", settings_.portraits.resolution }
            };

            root["hud"] = {
                { "iWantWidgets", settings_.hud.iWantWidgets },
                { "widgetRelevanceMode", settings_.hud.widgetRelevanceMode },
                { "widgetRelevancePercent", settings_.hud.widgetRelevancePercent },
                { "widgetBarLabelMode", settings_.hud.widgetBarLabelMode },
                { "widgetStyleMode", settings_.hud.widgetStyleMode },
                { "showConversionBar", settings_.hud.showConversionBar },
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
        writeMcmBridge(settings_);
        return true;
    }
}





