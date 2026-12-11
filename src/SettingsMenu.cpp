// SPDX-License-Identifier: GPL-3.0-or-later
// OMilkEconomy settings menu on SKSE Menu Framework (SMF).
//
// P140/P290: SMF is runtime-optional, uses the stable API header (LGPL-2.1,
// header-only, resolved dynamically from SKSEMenuFramework.dll at runtime —
// no link dependency) and never replaces settings.json as the source of
// truth. The render callbacks run on SMF's render path with the game frozen
// (SMF default), never on the SKSE task queue, so they cannot wedge menu
// transitions. Changes are applied live to the running engine and persisted
// with Config::Save() (the packaged Data folder first, else the legacy
// directory).

#include "OME/SettingsMenu.h"

#include "OME/Config.h"
#include "OME/Descriptions.h"
#include "OME/Driver.h"
#include "OME/Guards.h"
#include "OME/Integrations.h"
#include "OME/Locale.h"
#include "OME/State.h"
#include "OME/Widgets.h"

#include <RE/I/InputEvent.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <SKSEMenuFramework.h>

#include <atomic>
#include <cstdio>
#include <format>
#include <string>

namespace
{
    using namespace SKSEMenuFramework;

    constexpr int kLanguageCount = 7;

    std::atomic<bool> g_dirty{ false };
    bool              g_registered = false;

    // Page titles live as statics so the pointers handed to SMF stay valid.
    std::string g_pageGeneral;
    std::string g_pageProduction;
    std::string g_pageEconomy;
    std::string g_pageIntegrations;
    std::string g_pageLanguage;
    std::string g_pageDebug;

    constexpr const char* kLanguages[] = { "en", "es", "ko", "ru", "zh-CN", "fr", "de" };
    constexpr const char* kPregnancyModes[] = { "disableBoth", "preferFMR", "preferOMania" };

    [[nodiscard]] std::string text(std::string_view a_key)
    {
        return OME::Locale::Get(a_key);
    }

    // The config stores doubles; ImGui sliders take floats. Buffer locally
    // and write back on change.
    void sliderDouble(const char* a_label, double* a_value, float a_min, float a_max, const char* a_format)
    {
        float local = static_cast<float>(*a_value);
        if (ImGuiMCP::SliderFloat(a_label, &local, a_min, a_max, a_format)) {
            *a_value = local;
            g_dirty.store(true, std::memory_order_release);
        }
    }

    void reloadLocale()
    {
        const auto language = OME::Config::Get().general.language;
        if (const auto data = OME::Config::DataDirectory();
            data && std::filesystem::exists(*data / "locale.ini")) {
            OME::Locale::Load(*data / "locale.ini", language);
        } else if (const auto directory = OME::Config::Directory(); directory) {
            OME::Locale::Load(*directory / "locale.ini", language);
        } else {
            OME::Locale::Load("locale.ini", language);
        }
    }

    void markDirty(bool a_changed)
    {
        if (a_changed) {
            g_dirty.store(true, std::memory_order_release);
        }
    }

    // Shared footer: unsaved marker + save button.
    void saveFooter()
    {
        ImGuiMCP::Separator();
        ImGuiMCP::Spacing();
        if (g_dirty.load(std::memory_order_acquire)) {
            ImGuiMCP::Text("* %s", text("menu.unsaved").c_str());
        } else {
            ImGuiMCP::Text("%s", text("menu.saved").c_str());
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button(text("menu.save").c_str())) {
            if (OME::Config::Save()) {
                g_dirty.store(false, std::memory_order_release);
            }
        }
    }

    void __stdcall renderGeneral()
    {
        // Lazy production + widget re-apply while the menu is open (both are
        // throttled/cheap; the menu runs with the game frozen).
        OME::Driver::AdvanceProduction();
        OME::Widgets::TickMenu();

        auto& settings = OME::Config::Mutable();

        ImGuiMCP::SeparatorText("General");
        const bool debugChanged =
            ImGuiMCPComponents::ToggleButton("Debug enabled", &settings.general.debugEnabled);
        ImGuiMCP::SameLine();
        const bool logChanged =
            ImGuiMCPComponents::ToggleButton("Log to file", &settings.general.logToFile);
        markDirty(debugChanged);
        markDirty(logChanged);
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Write state.json on every change (immediateWrites)",
            &settings.persistence.immediateWrites));

        ImGuiMCP::SeparatorText("HUD");
        {
            // Optional HUD widgets toggle with immediate effect: enabling
            // creates them (when iWant's handle is known), disabling destroys.
            bool widgets = settings.hud.iWantWidgets;
            if (ImGuiMCPComponents::ToggleButton("HUD widgets (iWant Widgets)", &widgets)) {
                settings.hud.iWantWidgets = widgets;
                OME::Widgets::SetEnabled(widgets);
                markDirty(true);
            }
            static constexpr const char* kRelevance[] = {
                "Always while enabled",
                "Only when Milk Maid",
                "Fullness at/above X percent",
                "Sellable (sale threshold)"
            };
            if (ImGuiMCP::BeginCombo("Relevance", kRelevance[settings.hud.widgetRelevanceMode])) {
                for (int i = 0; i < 4; ++i) {
                    const bool isSelected = (i == settings.hud.widgetRelevanceMode);
                    if (ImGuiMCP::Selectable(kRelevance[i], isSelected) && !isSelected) {
                        settings.hud.widgetRelevanceMode = i;
                        OME::Widgets::UpdatePlayerStats();
                        markDirty(true);
                    }
                }
                ImGuiMCP::EndCombo();
            }
            if (settings.hud.widgetRelevanceMode == 2) {
                if (ImGuiMCP::SliderInt("Relevance percent", &settings.hud.widgetRelevancePercent, 0, 100)) {
                    OME::Widgets::UpdatePlayerStats();
                    markDirty(true);
                }
            }
            static constexpr const char* kBarLabels[] = {
                "None",
                "Percent",
                "Units",
                "Liters"
            };
            if (ImGuiMCP::BeginCombo("Overlay text (bars and jug)", kBarLabels[settings.hud.widgetBarLabelMode])) {
                for (int i = 0; i < 4; ++i) {
                    const bool isSelected = (i == settings.hud.widgetBarLabelMode);
                    if (ImGuiMCP::Selectable(kBarLabels[i], isSelected) && !isSelected) {
                        settings.hud.widgetBarLabelMode = i;
                        // Captions exist already: just re-apply visibility/text.
                        OME::Widgets::UpdatePlayerStats();
                        markDirty(true);
                    }
                }
                ImGuiMCP::EndCombo();
            }
            static constexpr const char* kHudStyles[] = {
                "Bars",
                "Jug icon"
            };
            const int styleIndex =
                (settings.hud.widgetStyleMode >= 0 && settings.hud.widgetStyleMode <= 1) ?
                    settings.hud.widgetStyleMode :
                    1;
            if (ImGuiMCP::BeginCombo("HUD style", kHudStyles[styleIndex])) {
                for (int i = 0; i < 2; ++i) {
                    const bool isSelected = (i == styleIndex);
                    if (ImGuiMCP::Selectable(kHudStyles[i], isSelected) && !isSelected) {
                        settings.hud.widgetStyleMode = i;
                        // Same live widget set: bars and jug are toggled by
                        // visibility, no recreate (no async-handle gap).
                        OME::Widgets::UpdatePlayerStats();
                        markDirty(true);
                    }
                }
                ImGuiMCP::EndCombo();
            }
            if (ImGuiMCP::SliderInt("Widget X", &settings.hud.widgetX, 0, 1279)) {
                OME::Widgets::ApplyPlacement();
                markDirty(true);
            }
            if (ImGuiMCP::SliderInt("Widget Y", &settings.hud.widgetY, 0, 719)) {
                OME::Widgets::ApplyPlacement();
                markDirty(true);
            }
            if (ImGuiMCP::SliderInt("Scale percent", &settings.hud.widgetScalePercent, 25, 200)) {
                // Cheap live zoom while dragging; the baked text size catches
                // up on release (recreate once, not per slider step).
                if (settings.hud.iWantWidgets && OME::Widgets::IsAvailable()) {
                    OME::Widgets::ApplyScale();
                }
                markDirty(true);
            }
            if (ImGuiMCP::IsItemDeactivatedAfterEdit()) {
                if (settings.hud.iWantWidgets && OME::Widgets::IsAvailable()) {
                    OME::Widgets::SetEnabled(false);
                    OME::Widgets::SetEnabled(true);
                }
                markDirty(true);
            }
        }
        if (!OME::Widgets::IsAvailable()) {
            ImGuiMCP::Text("* iWant Widgets.esl not detected; the toggles have no effect");
        } else if (OME::Widgets::IsNordicStyleActive()) {
            ImGuiMCP::Text("* Nordic UI style patch active (installed via FOMOD)");
        }

        ImGuiMCP::SeparatorText("Info");
        ImGuiMCP::Text("Current language: %s", settings.general.language.c_str());
        ImGuiMCP::Text("Page order: %s", [&] {
            static std::string order;
            order.clear();
            for (const auto& page : settings.general.pageOrder) {
                if (!order.empty()) {
                    order += ", ";
                }
                order += page;
            }
            return order.c_str();
        }());
        saveFooter();
    }

    void __stdcall renderProduction()
    {
        auto& production = OME::Config::Mutable().production;

        ImGuiMCP::SeparatorText("Capacity and growth");
        markDirty(ImGuiMCP::SliderInt("Units per liter", &production.unitsPerLiter, 1, 1000));
        markDirty(ImGuiMCP::SliderInt("Base capacity (units)", &production.baseCapacityUnits, 50, 5000));
        markDirty(ImGuiMCPComponents::ToggleButton("Rate equals capacity", &production.rateEqualsCapacity));
        markDirty(ImGuiMCP::SliderInt(
            "Capacity gain per liter produced", &production.limitGainUnitsPerLiterProduced, 0, 50));
        markDirty(ImGuiMCP::SliderInt("Initial Milk Maid percent", &production.initialMilkMaidPercent, 0, 100));

        ImGuiMCP::SeparatorText("Consumption");
        markDirty(ImGuiMCP::SliderInt("Consumption threshold percent", &production.consumptionThresholdPercent, 0, 100));
        markDirty(ImGuiMCP::SliderInt("Consumption window (hours)", &production.consumptionWindowHours, 1, 168));
        markDirty(ImGuiMCP::SliderInt(
            "Pregnancy consumption threshold percent", &production.pregnancyConsumptionThresholdPercent, 0, 100));

        ImGuiMCP::SeparatorText("Notice milestones (percent)");
        for (std::size_t i = 0; i < production.noticeMilestonesPercent.size(); ++i) {
            char label[64];
            std::snprintf(label, sizeof(label), "Milestone %zu", i + 1);
            markDirty(ImGuiMCP::SliderInt(label, &production.noticeMilestonesPercent[i], 0, 100));
        }

        ImGuiMCP::SeparatorText("Slowdown");
        markDirty(ImGuiMCP::SliderInt("Slowdown start percent", &production.slowdownStartPercent, 0, 100));
        markDirty(ImGuiMCP::SliderInt("Slowdown per extra percent", &production.slowdownPercentPerExtraPercent, 0, 10));
        markDirty(ImGuiMCP::SliderInt("Slowdown cap percent", &production.slowdownCapPercent, 0, 100));

        ImGuiMCP::SeparatorText("Body");
        markDirty(ImGuiMCP::SliderInt("Weight (kg) per liter", &production.weightKgPerLiter, 0, 10));

        ImGuiMCP::SeparatorText("Pregnancy");
        sliderDouble("Pregnancy production multiplier", &production.pregnancyProductionMultiplier, 0.0f, 5.0f, "%.2f");
        sliderDouble("Pregnancy bonus multiplier", &production.pregnancyProductionBonusMultiplier, 0.0f, 10.0f, "%.2f");
        markDirty(ImGuiMCPComponents::ToggleButton("Pregnancy limits growth", &production.pregnancyLimitGrowth));

        ImGuiMCP::SeparatorText("Display");
        markDirty(ImGuiMCP::SliderInt("UI decimal places", &production.uiDecimalPlaces, 0, 3));
        saveFooter();
    }

    void __stdcall renderEconomy()
    {
        auto& economy = OME::Config::Mutable().economy;

        ImGuiMCP::SeparatorText("NPC sales");
        markDirty(ImGuiMCP::SliderInt("NPC sale threshold percent", &economy.npcSaleThresholdPercent, 0, 100));
        sliderDouble("NPC sale fraction of fullness", &economy.npcSaleFractionOfFullness, 0.0f, 1.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("NPC sale cooldown hours", &economy.npcSaleCooldownHours, 0, 72));
        sliderDouble("NPC sale buyer radius", &economy.npcSaleRadius, 200.0f, 5000.0f, "%.0f");
        markDirty(ImGuiMCP::SliderInt("Fullness reduction per liter", &economy.fullnessReductionPerLiter, 0, 100));
        markDirty(ImGuiMCPComponents::ToggleButton("Exotic buyers include beasts", &economy.exoticBuyersIncludeBeasts));
        ImGuiMCP::SameLine();
        markDirty(ImGuiMCPComponents::ToggleButton("Exotic buyers include mod races", &economy.exoticBuyersIncludeModRaces));

        ImGuiMCP::SeparatorText("Player sales");
        markDirty(ImGuiMCPComponents::ToggleButton("Player sale uses inventory item", &economy.playerSaleUsesInventoryItem));
        ImGuiMCP::SameLine();
        markDirty(ImGuiMCPComponents::ToggleButton("Player sale uses dialog", &economy.playerSaleUsesDialog));

        ImGuiMCP::SeparatorText("Addiction");
        sliderDouble("Addiction bonus base percent", &economy.addictionBonusBasePercent, 0.0f, 50.0f, "%.1f");
        markDirty(ImGuiMCPComponents::ToggleButton("Addiction bonus linear", &economy.addictionBonusLinear));
        sliderDouble("Addiction liters per level", &economy.addictionLitersPerLevel, 1.0f, 50.0f, "%.1f");

        ImGuiMCP::SeparatorText("Lactacid");
        sliderDouble("Lactacid boost multiplier", &economy.lactacidBoostMultiplier, 1.0f, 10.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("Lactacid boost hours", &economy.lactacidBoostHours, 1, 48));
        markDirty(ImGuiMCPComponents::ToggleButton("Lactacid converts", &economy.lactacidConverts));

        ImGuiMCP::SeparatorText("OStim dose producer");
        sliderDouble("Base dose units", &economy.ostimBaseDoseUnits, 0.0f, 10.0f, "%.2f");
        sliderDouble("Speed scale per level", &economy.ostimSpeedScalePerLevel, 0.0f, 2.0f, "%.2f");
        sliderDouble("Orgasm bonus units", &economy.ostimOrgasmBonusUnits, 0.0f, 10.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("Scene cooldown (ms)", &economy.ostimSceneCooldownMs, 0, 60000));
        markDirty(ImGuiMCP::SliderInt("Minimum interval (ms)", &economy.ostimMinIntervalMs, 0, 30000));
        markDirty(ImGuiMCP::SliderInt("Orgasm cooldown (ms)", &economy.ostimOrgasmCooldownMs, 0, 60000));

        if (ImGuiMCP::CollapsingHeader("Fluids", ImGuiMCP::ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGuiMCP::Indent();
            for (auto& fluid : economy.fluids) {
                ImGuiMCP::PushID(fluid.key.c_str());
                ImGuiMCP::SeparatorText(OME::Locale::Get(std::format("fluid.{}", fluid.id)).c_str());
                ImGuiMCP::Text("(%s)", fluid.key.c_str());
                sliderDouble("Potency", &fluid.potency, 0.0f, 10.0f, "%.2f");
                markDirty(ImGuiMCP::SliderInt("Price per liter", &fluid.pricePerLiter, 0, 1000));
                ImGuiMCP::PopID();
            }
            ImGuiMCP::Unindent();
        }
        saveFooter();
    }

    void __stdcall renderIntegrations()
    {
        auto& integrations = OME::Config::Mutable().integrations;

        if (ImGuiMCP::CollapsingHeader(
                "Status (declared + detected at runtime)", ImGuiMCP::ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGuiMCP::Indent();
            for (const auto& definition : OME::Integrations::Definitions) {
                const auto id = static_cast<OME::Integrations::ID>(definition.id);
                const bool detected = OME::Integrations::IsDetected(id);
                const bool active = OME::Integrations::IsActive(id);
                ImGuiMCP::Bullet();
                ImGuiMCP::SameLine();
                ImGuiMCP::Text("%s", definition.name.data());
                ImGuiMCP::SameLine();
                if (active) {
                    ImGuiMCP::Text("[active]");
                } else if (detected) {
                    ImGuiMCP::Text("[detected, inactive]");
                } else {
                    ImGuiMCP::Text("[not installed]");
                }
            }
            if (OME::Integrations::HasPregnancyConflict()) {
                ImGuiMCP::Text("* Pregnancy sources disabled: FMR + OMania conflict (pregnancyConflictResolution)");
            }
            ImGuiMCP::Text("Active: %zu / declared %zu",
                OME::Integrations::ActiveCount(),
                OME::Config::Get().integrations.optionalPlugins.size());
            ImGuiMCP::Unindent();
        }

        ImGuiMCP::SeparatorText("OStim");
        markDirty(ImGuiMCPComponents::ToggleButton("OStim: no furniture", &integrations.ostimNoFurniture));
        ImGuiMCP::SameLine();
        markDirty(ImGuiMCPComponents::ToggleButton("OStim: no auto mode", &integrations.ostimNoAutoMode));
        ImGuiMCP::Text("Minimum version: %s", integrations.ostimMinVersion.c_str());

        ImGuiMCP::SeparatorText("Womb tattoo");
        markDirty(ImGuiMCPComponents::ToggleButton("Womb tattoo only on abuse", &integrations.tattooAbuseOnly));
        markDirty(ImGuiMCP::SliderInt("Chance percent", &integrations.tattooChancePercent, 0, 100));
        markDirty(ImGuiMCP::SliderInt("Fade hours", &integrations.tattooFadeHours, 1, 720));
        markDirty(ImGuiMCP::SliderInt("Mode", &integrations.tattooMode, 0, 2));

        ImGuiMCP::SeparatorText("Pregnancy conflict resolution");
        int mode = 0;
        for (int i = 0; i < 3; ++i) {
            if (integrations.pregnancyConflictResolution == kPregnancyModes[i]) {
                mode = i;
                break;
            }
        }
        if (ImGuiMCP::BeginCombo("Resolution", kPregnancyModes[mode])) {
            for (int i = 0; i < 3; ++i) {
                const bool isSelected = (i == mode);
                if (ImGuiMCP::Selectable(kPregnancyModes[i], isSelected) && !isSelected) {
                    integrations.pregnancyConflictResolution = kPregnancyModes[i];
                    markDirty(true);
                }
            }
            ImGuiMCP::EndCombo();
        }
        saveFooter();
    }

    void __stdcall renderLanguage()
    {
        auto& language = OME::Config::Mutable().general.language;

        ImGuiMCP::SeparatorText("Language");
        int selected = 0;
        for (int i = 0; i < kLanguageCount; ++i) {
            if (language == kLanguages[i]) {
                selected = i;
                break;
            }
        }
        if (ImGuiMCP::BeginCombo("Language", kLanguages[selected])) {
            for (int i = 0; i < kLanguageCount; ++i) {
                const bool isSelected = (i == selected);
                if (ImGuiMCP::Selectable(kLanguages[i], isSelected) && !isSelected) {
                    language = kLanguages[i];
                    reloadLocale();
                    markDirty(true);
                    OME::Descriptions::Sync();
                }
            }
            ImGuiMCP::EndCombo();
        }
        ImGuiMCP::SeparatorText("Page titles (live preview)");
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("%s / %s / %s / %s / %s / %s",
            OME::Locale::Get("menu.general").c_str(),
            OME::Locale::Get("menu.production").c_str(),
            OME::Locale::Get("menu.economy").c_str(),
            OME::Locale::Get("menu.integrations").c_str(),
            OME::Locale::Get("menu.language").c_str(),
            OME::Locale::Get("menu.debug").c_str());
        saveFooter();
    }

    void __stdcall renderDebug()
    {
        const auto* declaration = SKSE::PluginDeclaration::GetSingleton();

        ImGuiMCP::SeparatorText("Runtime");
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("OMilkEconomy %s",
            declaration ? declaration->GetVersion().string(".").c_str() : "0.0.1-dev");
        const auto status = OME::Guards::GetStatus();
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("Guard status: %s",
            status == OME::Guards::Status::Ready ? "Ready" :
            status == OME::Guards::Status::Degraded ? "Degraded" :
            status == OME::Guards::Status::Blocked ? "Blocked" : "Pending");
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("SKSE: 0x%08X / OStim: 0x%08X (minimum %s)",
            OME::Guards::SKSEVersion(), OME::Guards::OStimVersion(),
            OME::Config::Get().integrations.ostimMinVersion.c_str());

        ImGuiMCP::SeparatorText("Integrations");
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("Active: %zu / declared %zu",
            OME::Integrations::ActiveCount(),
            OME::Config::Get().integrations.optionalPlugins.size());

        ImGuiMCP::SeparatorText("State");
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("Tracked actors: %zu", OME::State::ActorCount());
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("State folder: %s", OME::State::SaveName().c_str());
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("State dirty: %s", OME::State::IsDirty() ? "yes" : "no");
        ImGuiMCP::Spacing();
        if (ImGuiMCP::Button("Write state.json now")) {
            OME::State::Save(true);
        }
        saveFooter();
    }
}

namespace OME::SettingsMenu
{
    void Register()
    {
        if (g_registered) {
            return;
        }

        // Runtime detection per P140: GetMenuFrameworkModule() resolves the
        // loaded DLL (MO2/VFS-proof, unlike the header's IsInstalled() which
        // checks a real Data path).
        if (!GetMenuFrameworkModule()) {
            SKSE::log::info(
                "OME: SKSE Menu Framework not loaded; settings menu unavailable (settings.json still honored)");
            return;
        }

        const auto version = SKSEMenuFramework::GetMenuFrameworkVersion();
        if (version <= 0.0f) {
            SKSE::log::warn(
                "OME: SKSE Menu Framework present but its API is not reachable; settings menu not registered");
            return;
        }

        // Statics keep the pointers handed to SMF alive for the session.
        g_pageGeneral = OME::Locale::Get("menu.general");
        g_pageProduction = OME::Locale::Get("menu.production");
        g_pageEconomy = OME::Locale::Get("menu.economy");
        g_pageIntegrations = OME::Locale::Get("menu.integrations");
        g_pageLanguage = OME::Locale::Get("menu.language");
        g_pageDebug = OME::Locale::Get("menu.debug");

        SetSection("OMilkEconomy");
        AddSectionItem(g_pageGeneral, renderGeneral);
        AddSectionItem(g_pageProduction, renderProduction);
        AddSectionItem(g_pageEconomy, renderEconomy);
        AddSectionItem(g_pageIntegrations, renderIntegrations);
        AddSectionItem(g_pageLanguage, renderLanguage);
        AddSectionItem(g_pageDebug, renderDebug);

        g_registered = true;
        SKSE::log::info("OME: settings menu registered in SKSE Menu Framework (v{:.1f})", version);
    }
}
