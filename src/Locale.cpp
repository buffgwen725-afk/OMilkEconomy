// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Locale.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace
{
    std::string trim(std::string_view a_text)
    {
        const auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
        while (!a_text.empty() && isSpace(static_cast<unsigned char>(a_text.front()))) {
            a_text.remove_prefix(1);
        }
        while (!a_text.empty() && isSpace(static_cast<unsigned char>(a_text.back()))) {
            a_text.remove_suffix(1);
        }
        return std::string(a_text);
    }

    std::string lowercase(std::string_view a_text)
    {
        std::string result(a_text);
        std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return result;
    }

    const std::unordered_map<std::string, std::string>& englishFallback()
    {
        static const std::unordered_map<std::string, std::string> table{
            { "menu.general", "General" },
            { "menu.production", "Production" },
            { "menu.economy", "Economy" },
            { "menu.integrations", "Integrations" },
            { "menu.language", "Language" },
            { "menu.debug", "Debug" },
            { "fluid.0", "Milk" },
            { "fluid.1", "Dense" },
            { "fluid.2", "Futanari milk" },
            { "fluid.3", "Futanari semen" },
            { "fluid.4", "Semen" },
            { "reason.dose", "Dose" },
            { "reason.sale", "Sale" },
            { "reason.conversion", "Conversion" },
            { "reason.addiction", "Addiction" },
            { "reason.threshold", "Threshold" },
            { "event.milkdose", "Milk dose" },
            { "event.milksold", "Milk sold" },
            { "event.converted", "Converted" },
            { "event.addictionchanged", "Addiction changed" },
            { "config.loaded", "Configuration loaded" },
            { "config.missing", "Configuration file missing; using defaults" },
            { "locale.missing", "Translation file missing; using English" },
            { "ui.messagebox.critical", "OMilkEconomy cannot start. {0} The core will stay inactive. See SKSE.log for details." },
            { "production.converted", "OMilkEconomy: converted to Milk Maid" },
            { "production.self_milk", "OMilkEconomy: collected milk" },
            { "production.self_semen", "OMilkEconomy: collected semen" },
            { "production.ostim_semen", "OMilkEconomy: collected a semen jar" },
            { "production.milk_self_complete", "OMilkEconomy: extraction complete" },
            { "production.milk_self_cancelled", "OMilkEconomy: extraction stopped" },
            { "production.futa_self_milk", "OMilkEconomy: collected futanari milk and semen" },
            { "production.milestone", "OMilkEconomy: {0}% full" },
            { "state.loaded", "OMilkEconomy state restored" },
            { "state.saved", "OMilkEconomy state saved" },
            { "state.error", "OMilkEconomy state file is invalid, starting with defaults" },
            { "guard.ready", "OMilkEconomy guards passed" },
            { "guard.degraded", "OMilkEconomy is running with degraded integrations" },
            { "guard.blocked", "OMilkEconomy core is disabled because a critical guard failed" },
            { "guard.skse.fail", "SKSE {0} or newer is required (found {1})" },
            { "guard.ostim.missing", "OStim was not detected" },
            { "guard.ostim.old", "OStim {0} or newer is required (found {1})" },
            { "guard.esp.missing", "OMilkEconomy.esp is not loaded" },
            { "guard.settings.defaults", "settings.json is missing or invalid, built-in defaults are in use" },
            { "integration.optional.missing", "Declared optional integration {0} is not installed, only that block is disabled" }
        };
        return table;
    }
}

namespace OME
{
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> Locale::tables_{};
    std::string Locale::language_{ "en" };
    std::uint32_t Locale::revision_{ 0 };

    void Locale::Load(const std::filesystem::path& a_path, std::string_view a_language)
    {
        ++revision_;
        tables_.clear();

        language_ = lowercase(a_language);
        if (language_.empty()) {
            language_ = "en";
        }

        std::ifstream stream(a_path);
        if (!stream.is_open()) {
            SKSE::log::warn("OME: {} not found; using English strings", a_path.string());
            language_ = "en";
            return;
        }

        std::string section;
        std::string line;
        bool        firstLine = true;

        while (std::getline(stream, line)) {
            if (firstLine) {
                firstLine = false;
                if (line.size() >= 3 &&
                    static_cast<unsigned char>(line[0]) == 0xEF &&
                    static_cast<unsigned char>(line[1]) == 0xBB &&
                    static_cast<unsigned char>(line[2]) == 0xBF) {
                    line.erase(0, 3);
                }
            }

            if (const auto comment = line.find_first_of(";#"); comment != std::string::npos) {
                line.erase(comment);
            }

            line = trim(line);
            if (line.empty()) {
                continue;
            }

            if (line.front() == '[' && line.back() == ']') {
                section = lowercase(std::string_view(line).substr(1, line.size() - 2));
                continue;
            }

            const auto separator = line.find('=');
            if (separator == std::string::npos || section.empty()) {
                continue;
            }

            auto key = trim(std::string_view(line).substr(0, separator));
            const auto value = trim(std::string_view(line).substr(separator + 1));
            if (key.empty()) {
                continue;
            }
            key = lowercase(key);
            tables_[section][key] = value;
        }

        // The settings combo historically used "zh"; the locale file uses
        // [zh-CN]. Accept both without falling back to English.
        if (language_ == "zh" && tables_.contains("zh-cn")) {
            language_ = "zh-cn";
        }

        if (!tables_.contains(language_)) {
            SKSE::log::warn("OME: language '{}' not present in locale.ini; falling back to English", language_);
            language_ = "en";
        }
    }

    std::string Locale::Get(std::string_view a_key)
    {
        const auto key = lowercase(a_key);

        if (const auto selected = tables_.find(language_); selected != tables_.end()) {
            if (const auto value = selected->second.find(key); value != selected->second.end()) {
                return value->second;
            }
        }

        if (const auto english = tables_.find("en"); english != tables_.end()) {
            if (const auto value = english->second.find(key); value != english->second.end()) {
                return value->second;
            }
        }

        if (const auto value = englishFallback().find(key); value != englishFallback().end()) {
            return value->second;
        }

        return std::string(a_key);
    }

    std::uint32_t Locale::Revision() noexcept
    {
        return revision_;
    }
}
