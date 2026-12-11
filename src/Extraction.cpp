// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Extraction.h"

#include "OME/Config.h"
#include "OME/Driver.h"

#include <RE/A/Actor.h>
#include <RE/B/BGSBipedObjectForm.h>
#include <RE/B/BGSKeyword.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectARMO.h>
#include <RE/T/TESObjectREFR.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_map>
#include <windows.h>

namespace
{
    struct WornFlags
    {
        bool milk{ false };
        bool semen{ false };
    };

    struct WornCacheEntry
    {
        ULONGLONG  tick{ 0 };
        WornFlags  flags{};
    };

    std::unordered_map<std::string, RE::BGSKeyword*> g_keywordCache;
    std::unordered_map<RE::FormID, double>           g_lastAuto;
    std::unordered_map<RE::FormID, WornCacheEntry>   g_wornCache;

    constexpr ULONGLONG kWornCacheMs = 250;

    [[nodiscard]] RE::BGSKeyword* lookupKeyword(std::string_view a_editorID)
    {
        if (a_editorID.empty()) {
            return nullptr;
        }
        const std::string key(a_editorID);
        if (const auto it = g_keywordCache.find(key);
            it != g_keywordCache.end()) {
            return it->second;
        }

        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return nullptr;
        }
        for (auto* keyword : data->GetFormArray<RE::BGSKeyword>()) {
            if (!keyword) {
                continue;
            }
            const char* editorID = keyword->GetFormEditorID();
            if (editorID && key == editorID) {
                g_keywordCache.emplace(key, keyword);
                return keyword;
            }
        }

        // Fallback for a load order where the keyword's EditorID was renamed
        // by a patch but the shipped record keeps its form ID.
        RE::BGSKeyword* fallback = nullptr;
        if (a_editorID == "OME_ExtractionMilkKeyword") {
            fallback = data->LookupForm<RE::BGSKeyword>(
                0x35FA, "OMilkEconomy.esp");
        } else if (a_editorID == "OME_ExtractionSemenKeyword") {
            fallback = data->LookupForm<RE::BGSKeyword>(
                0x35FB, "OMilkEconomy.esp");
        }
        if (fallback) {
            g_keywordCache.emplace(key, fallback);
        }
        return fallback;
    }

    [[nodiscard]] bool hasAnyKeyword(const RE::BGSKeywordForm* a_form,
        const std::vector<std::string>& a_keywords)
    {
        if (!a_form) {
            return false;
        }
        for (const auto& name : a_keywords) {
            if (auto* keyword = lookupKeyword(name);
                keyword && a_form->HasKeyword(keyword)) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool armorHasKeyword(const RE::TESObjectARMO* a_armor,
        const std::vector<std::string>& a_keywords)
    {
        return a_armor && hasAnyKeyword(a_armor, a_keywords);
    }

    [[nodiscard]] WornFlags scanWorn(RE::Actor* a_actor)
    {
        WornFlags flags;
        if (!a_actor) {
            return flags;
        }
        const auto& cfg = OME::Config::Get().extraction;
        if (cfg.milkKeywords.empty() && cfg.semenKeywords.empty()) {
            return flags;
        }

        // Walk the 32 biped slots instead of copying the whole inventory map.
        // The same armor can cover several slots; stop as soon as both fluids
        // have been found.
        for (int bit = 0; bit < 32; ++bit) {
            const auto slot = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(
                1u << bit);
            auto* armor = a_actor->GetWornArmor(slot);
            if (!armor) {
                continue;
            }
            if (!flags.milk && armorHasKeyword(armor, cfg.milkKeywords)) {
                flags.milk = true;
            }
            if (!flags.semen && armorHasKeyword(armor, cfg.semenKeywords)) {
                flags.semen = true;
            }
            if (flags.milk && flags.semen) {
                break;
            }
        }
        return flags;
    }

    [[nodiscard]] WornFlags wornFlags(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return {};
        }
        const auto id = a_actor->GetFormID();
        const auto now = GetTickCount64();
        if (const auto it = g_wornCache.find(id); it != g_wornCache.end() &&
            now >= it->second.tick &&
            now - it->second.tick < kWornCacheMs) {
            return it->second.flags;
        }
        const auto flags = scanWorn(a_actor);
        if (g_wornCache.size() > 2048) {
            g_wornCache.clear();
        }
        g_wornCache[id] = { now, flags };
        return flags;
    }
}

namespace OME::Extraction
{
    void Reset()
    {
        g_keywordCache.clear();
        g_lastAuto.clear();
        g_wornCache.clear();
    }

    bool IsWearingExtractor(RE::Actor* a_actor, bool a_semen)
    {
        if (!a_actor) {
            return false;
        }
        const auto flags = wornFlags(a_actor);
        return a_semen ? flags.semen : flags.milk;
    }

    bool HasExtractionKeyword(RE::TESObjectREFR* a_ref, bool a_semen)
    {
        if (!a_ref) {
            return false;
        }
        const auto& cfg = OME::Config::Get().extraction;
        const auto& keywords = a_semen ? cfg.semenKeywords : cfg.milkKeywords;
        if (keywords.empty()) {
            return false;
        }

        for (const auto& name : keywords) {
            auto* keyword = lookupKeyword(name);
            if (keyword && a_ref->HasKeyword(keyword)) {
                return true;
            }
        }
        if (auto* actor = a_ref->As<RE::Actor>()) {
            return IsWearingExtractor(actor, a_semen);
        }
        return false;
    }

    double Extract(RE::Actor* a_source, double a_units, bool a_semen,
        const char* a_cause)
    {
        if (!a_source || a_units <= 0.0) {
            return 0.0;
        }
        return a_semen ?
                   OME::Driver::ExtractSemen(a_source, a_units, a_cause) :
                   OME::Driver::ExtractMilk(a_source, a_units, a_cause);
    }

    double ExtractFromArmor(RE::Actor* a_source, double a_units, bool a_semen,
        const char* a_cause)
    {
        if (!IsWearingExtractor(a_source, a_semen)) {
            return 0.0;
        }
        return Extract(a_source, a_units, a_semen, a_cause);
    }

    void TickArmor(RE::Actor* a_actor, double a_now)
    {
        if (!a_actor || a_actor->IsDead() || a_now <= 0.0) {
            return;
        }
        const auto& cfg = OME::Config::Get().extraction;
        if (!cfg.armorAutoEnabled || cfg.armorUnitsPerTick <= 0.0) {
            return;
        }

        const auto flags = wornFlags(a_actor);
        const bool milk = flags.milk;
        const bool semen = flags.semen;
        if (!milk && !semen) {
            return;
        }

        const double interval = (std::max)(0.01, cfg.armorIntervalHours);
        const auto id = a_actor->GetFormID();
        if (const auto it = g_lastAuto.find(id); it != g_lastAuto.end()) {
            const double last = it->second;
            if (a_now >= last && a_now - last < interval) {
                return;
            }
        }
        g_lastAuto[id] = a_now;

        // Do not call AdvanceProduction from inside the production tick: this
        // actor is already current and re-entering the global advance would
        // recurse through the process list.
        if (milk) {
            (void)OME::Driver::ExtractMilk(
                a_actor, cfg.armorUnitsPerTick, "armor", 0, false);
        }
        if (semen) {
            (void)OME::Driver::ExtractSemen(
                a_actor, cfg.armorUnitsPerTick, "armor", 0, false);
        }
    }
}
