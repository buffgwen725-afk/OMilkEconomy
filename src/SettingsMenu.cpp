// SPDX-License-Identifier: GPL-3.0-or-later
// OMilkEconomy settings menu on SKSE Menu Framework (SMF).
//
// P140/P290: SMF is runtime-optional, uses the stable API header (LGPL-2.1,
// header-only, resolved dynamically from SKSEMenuFramework.dll at runtime â€”
// no link dependency) and never replaces settings.json as the source of
// truth. The render callbacks run on SMF's render path with the game frozen
// (SMF default), never on the SKSE task queue, so they cannot wedge menu
// transitions. Changes are applied live to the running engine and persisted
// with Config::Save() (the user SKSE\Plugins\OMilkEconomy folder; the packaged
// Data folder only provides read-only defaults).

#include "OME/SettingsMenu.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Consent.h"
#include "OME/DebugReport.h"
#include "OME/Descriptions.h"
#include "OME/Driver.h"
#include "OME/Engine.h"
#include "OME/Extraction.h"
#include "OME/Factions.h"
#include "OME/Features.h"
#include "OME/Fhu.h"
#include "OME/Guards.h"
#include "OME/Integrations.h"
#include "OME/Locale.h"
#include "OME/Magelight.h"
#include "OME/Market.h"
#include "OME/Management.h"
#include "OME/PortraitRender.h"
#include "OME/Traits.h"
#include "OME/State.h"
#include "OME/Widgets.h"
#include "OME/Withdrawal.h"

#include <RE/A/AlchemyItem.h>
#include <RE/I/InputEvent.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectBOOK.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <SKSEMenuFramework.h>

#include <atomic>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdio>
#include <filesystem>
#include <format>
#include <string>

namespace
{
    using namespace SKSEMenuFramework;

    constexpr int kLanguageCount = 7;

    std::atomic<bool> g_dirty{ false };
    bool              g_registered = false;
    char              g_debugStatus[512]{};

    // Page titles live as statics so the pointers handed to SMF stay valid.
    std::string g_pageGeneral;
    std::string g_pageProduction;
    std::string g_pageEconomy;
    std::string g_pageMarket;
    std::string g_pageManagement;
    std::string g_pageBloodline;
    std::string g_pageTraits;
    std::string g_pageIntegrations;
    std::string g_pageLanguage;
    std::string g_pageDebug;

    constexpr const char* kLanguages[] = { "en", "es", "ko", "ru", "zh-CN", "fr", "de" };
    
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

    // Nordic MCM pass: more breathing room between controls and a warm gold
    // separator/header tint. RAII keeps the ImGui stack balanced even when a
    // page returns early.
    struct PageStyle
    {
        PageStyle()
        {
            ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_ItemSpacing,
                ImGuiMCP::ImVec2(8.0f, 8.0f));
            ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_FramePadding,
                ImGuiMCP::ImVec2(6.0f, 4.0f));
            ImGuiMCP::PushStyleVar(ImGuiMCP::ImGuiStyleVar_ItemInnerSpacing,
                ImGuiMCP::ImVec2(5.0f, 5.0f));
            ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Separator,
                ImGuiMCP::ImVec4(0.72f, 0.58f, 0.35f, 0.45f));
            ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_Header,
                ImGuiMCP::ImVec4(0.72f, 0.58f, 0.35f, 0.16f));
            ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_HeaderHovered,
                ImGuiMCP::ImVec4(0.72f, 0.58f, 0.35f, 0.26f));
            ImGuiMCP::PushStyleColor(ImGuiMCP::ImGuiCol_HeaderActive,
                ImGuiMCP::ImVec4(0.72f, 0.58f, 0.35f, 0.34f));
        }
        ~PageStyle()
        {
            ImGuiMCP::PopStyleColor(4);
            ImGuiMCP::PopStyleVar(3);
        }
    };

    // Debug helper: grants the next missing 64-bit trait. Lets testers verify
    // the 52-trait display/effects without waiting for a capstone or reroll.
    std::string grantExpansionTrait(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return "No actor selected";
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state) {
            return "Actor has no OME state";
        }
        constexpr std::array<std::uint64_t, 22> expansion{
            OME::Traits::kMilkbound, OME::Traits::kCraving,
            OME::Traits::kSteady, OME::Traits::kPearShape,
            OME::Traits::kHourglass, OME::Traits::kSoftBelly,
            OME::Traits::kAmazonian, OME::Traits::kMilky,
            OME::Traits::kFertile, OME::Traits::kBrood,
            OME::Traits::kSilverTongue, OME::Traits::kHaggler,
            OME::Traits::kRenowned, OME::Traits::kDiscreet,
            OME::Traits::kTease, OME::Traits::kResilient,
            OME::Traits::kFreeflow, OME::Traits::kEnduring,
            OME::Traits::kLacadict, OME::Traits::kClean,
            OME::Traits::kTaskmaster, OME::Traits::kNotorious
        };
        for (const auto bit : expansion) {
            if ((state->traits & bit) != 0) {
                continue;
            }
            OME::State::Mutate(a_actor->GetFormID(),
                [bit](OME::State::ActorState& a_state) {
                    a_state.traits |= bit;
                });
            for (const auto& trait : OME::Traits::All()) {
                if (trait.bit == bit) {
                    return std::format("Granted trait: {}", trait.name);
                }
            }
            return "Trait granted";
        }
        return "All 64-bit expansion traits already present";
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
        PageStyle style;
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
            // Magelight/UIHOLD HUD view toggle with immediate effect.
            bool widgets = settings.hud.iWantWidgets;
            if (ImGuiMCPComponents::ToggleButton("HUD widgets (Magelight / UIHOLD)", &widgets)) {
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
            if (ImGuiMCP::BeginCombo("Number over icon", kBarLabels[settings.hud.widgetBarLabelMode])) {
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
            (void)kHudStyles;
            settings.hud.widgetStyleMode = 1;
            if (ImGuiMCP::Checkbox("Show conversion icon", &settings.hud.showConversionBar)) {
                OME::Widgets::UpdatePlayerStats();
                markDirty(true);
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
                if (settings.hud.iWantWidgets && OME::Widgets::IsAvailable()) {
                    OME::Widgets::ApplyScale();
                }
                markDirty(true);
            }
        }
        if (!OME::Widgets::IsAvailable()) {
            ImGuiMCP::Text("* Magelight HUD view not available; the toggles have no effect");
        } else if (OME::Widgets::UsesHoldStyle()) {
            ImGuiMCP::Text("* UIHOLD detected: the HUD uses The Hold look");
        }

        if (ImGuiMCP::CollapsingHeader("Portraits, info and storage")) {
            ImGuiMCP::Indent();
        ImGuiMCP::SeparatorText("Portraits");
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Render roster portraits with Mesh Rendering Framework",
            &settings.portraits.renderWithMrf));
        {
            static constexpr const char* kPortraitResolutions[] = {
                "256 x 256 (default)",
                "512 x 512 (sharper, heavier)"
            };
            const int index = settings.portraits.resolution >= 384 ? 1 : 0;
            if (ImGuiMCP::BeginCombo(
                    "Portrait resolution", kPortraitResolutions[index])) {
                for (int i = 0; i < 2; ++i) {
                    const bool selected = i == index;
                    if (ImGuiMCP::Selectable(
                            kPortraitResolutions[i], selected) &&
                        !selected) {
                        settings.portraits.resolution = i == 0 ? 256 : 512;
                        markDirty(true);
                    }
                }
                ImGuiMCP::EndCombo();
            }
        }
        if (!OME::PortraitRender::Available()) {
            ImGuiMCP::Text("* Mesh Rendering Framework not detected; packaged fallback portraits are used.");
        } else if (!settings.portraits.renderWithMrf) {
            ImGuiMCP::Text("* Rendering disabled; packaged fallback portraits are used.");
        } else {
            ImGuiMCP::Text("* Real NPC portraits are generated in the background while Management is open.");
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

        ImGuiMCP::SeparatorText("Storage");
        {
            const auto user = OME::Config::Directory();
            const auto data = OME::Config::DataDirectory();
            const auto source = OME::Config::SourcePath();
            const auto state = OME::State::FilePath();

            ImGuiMCP::TextWrapped("User data: %s",
                user ? user->string().c_str() : "(not available)");
            ImGuiMCP::TextWrapped("Packaged defaults: %s",
                data ? data->string().c_str() : "(not available)");
            ImGuiMCP::TextWrapped("Active save: %s",
                OME::State::SaveName().c_str());

            if (source.empty()) {
                ImGuiMCP::TextWrapped("Settings: built-in defaults (v%d)",
                    OME::Config::SchemaVersion());
            } else {
                const auto backup = source.parent_path() / "settings.json.bak";
                ImGuiMCP::TextWrapped(
                    "Settings: %s (v%d, backup %s)",
                    source.string().c_str(),
                    OME::Config::SchemaVersion(),
                    std::filesystem::exists(backup) ? "yes" : "no");
            }

            if (state) {
                const auto backup = state->parent_path() / "state.json.bak";
                ImGuiMCP::TextWrapped(
                    "State: %s (v%d, backup %s)",
                    state->string().c_str(),
                    OME::State::SchemaVersion(),
                    std::filesystem::exists(backup) ? "yes" : "no");
            } else {
                ImGuiMCP::TextWrapped("State: (not available)");
            }

            if (user) {
                ImGuiMCP::TextWrapped("Generated portraits: %s",
                    (*user / "portraits" / "generated").string().c_str());
            }
        }
        ImGuiMCP::Unindent();
        }
        saveFooter();
    }

    void __stdcall renderProduction()
    {
        PageStyle style;
        auto& production = OME::Config::Mutable().production;

        ImGuiMCP::SeparatorText("Capacity and growth");
        markDirty(ImGuiMCP::SliderInt("Units per liter", &production.unitsPerLiter, 1, 1000));
        markDirty(ImGuiMCP::SliderInt("Base capacity (units)", &production.baseCapacityUnits, 50, 5000));
        markDirty(ImGuiMCPComponents::ToggleButton("Rate equals capacity", &production.rateEqualsCapacity));
        sliderDouble(
            "Capacity gain per liter produced", &production.limitGainUnitsPerLiterProduced, 0.0f, 50.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("Initial Milk Maid percent", &production.initialMilkMaidPercent, 0, 100));
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Skip protected NPCs", &production.initialMilkMaidSkipProtected));
        sliderDouble("NPC update interval (hours)", &production.npcUpdateIntervalHours, 0.0f, 24.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("NPC catch-up max per tick", &production.npcCatchupMaxPerTick, 1, 16));
        ImGuiMCP::Text("NPCs are lazy by default; 0 = every tick (constant).");

        ImGuiMCP::SeparatorText("Futa");
        sliderDouble(
            "Futa production multiplier", &production.futaProductionMultiplier, 0.0f, 2.0f, "%.2f");
        ImGuiMCP::Text("Scales milk and semen together; 0.5 keeps the combined output equal to one fluid.");

        static char milkMaidStatus[160] = "";
        if (ImGuiMCP::Button("Reroll initial Milk Maids")) {
            const int selected = OME::Factions::RerollInitialMilkMaids();
            std::snprintf(milkMaidStatus, sizeof(milkMaidStatus), "Reroll: %d selected", selected);
        }
        if (milkMaidStatus[0] != '\0') {
            ImGuiMCP::Text("%s", milkMaidStatus);
        }

        ImGuiMCP::SeparatorText("NPC Milk Maid rules");
        ImGuiMCP::Text("Force specific NPCs to be Milk Maids (overrides protected skip).");
        if (ImGuiMCP::Button("Add last activated NPC")) {
            auto* actor = OME::Factions::LastActivatedActor();
            if (actor && actor != RE::PlayerCharacter::GetSingleton()) {
                if (OME::Factions::AddMilkMaidRule(actor->GetFormID())) {
                    std::snprintf(milkMaidStatus, sizeof(milkMaidStatus),
                        "Rule added: %08X", actor->GetFormID());
                } else {
                    std::snprintf(milkMaidStatus, sizeof(milkMaidStatus),
                        "Could not add the last activated NPC.");
                }
            } else {
                std::snprintf(milkMaidStatus, sizeof(milkMaidStatus),
                    "Activate an NPC first.");
            }
        }

        static char ruleFormID[16] = "";
        ImGuiMCP::InputText("FormID (hex)", ruleFormID, sizeof(ruleFormID));
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button("Add rule")) {
            try {
                const auto id = static_cast<RE::FormID>(std::stoul(ruleFormID, nullptr, 0));
                if (OME::Factions::AddMilkMaidRule(id)) {
                    std::snprintf(milkMaidStatus, sizeof(milkMaidStatus),
                        "Rule added: %08X", id);
                    ruleFormID[0] = '\0';
                } else {
                    std::snprintf(milkMaidStatus, sizeof(milkMaidStatus),
                        "Form is not an actor/base.");
                }
            } catch (...) {
                std::snprintf(milkMaidStatus, sizeof(milkMaidStatus), "Invalid FormID.");
            }
        }

        const auto rules = OME::State::MilkMaidRules();
        if (rules.empty()) {
            ImGuiMCP::Text("No rules.");
        } else {
            for (const auto id : rules) {
                const auto* form = RE::TESForm::LookupByID(id);
                const char* name = form ? form->GetName() : nullptr;
                ImGuiMCP::Text("%08X %s", id, name ? name : "");
                ImGuiMCP::SameLine();
                ImGuiMCP::PushID(static_cast<int>(id));
                if (ImGuiMCP::Button("Remove")) {
                    OME::Factions::RemoveMilkMaidRule(id);
                    std::snprintf(milkMaidStatus, sizeof(milkMaidStatus),
                        "Rule removed: %08X", id);
                }
                ImGuiMCP::PopID();
            }
        }

        if (ImGuiMCP::CollapsingHeader("Consumption, body, quality and progression")) {
            ImGuiMCP::Indent();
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

        ImGuiMCP::SeparatorText("Overfull discomfort");
        markDirty(ImGuiMCPComponents::ToggleButton("Enable overfull discomfort", &production.discomfortEnabled));
        sliderDouble("Discomfort defense percent", &production.discomfortDefensePercent, 0.0f, 100.0f, "%.0f");
        sliderDouble("Discomfort health percent", &production.discomfortHealthPercent, 0.0f, 100.0f, "%.0f");
        sliderDouble("Discomfort arousal per minute", &production.discomfortArousalPerMinute, 0.0f, 20.0f, "%.1f");
        markDirty(ImGuiMCPComponents::ToggleButton("Discomfort uses semen", &production.discomfortUsesSemen));
        ImGuiMCP::Text("Starts at the slowdown start percent.");

        ImGuiMCP::SeparatorText("Body");
        markDirty(ImGuiMCP::SliderInt("Weight (kg) per liter", &production.weightKgPerLiter, 0, 10));
        markDirty(ImGuiMCP::SliderInt("Dense unlock liters", &production.denseUnlockLiters, 0, 100));
        markDirty(ImGuiMCP::SliderInt("Dense chance at unlock %", &production.denseChanceAtUnlockPercent, 0, 100));
        markDirty(ImGuiMCP::SliderInt("Dense chance per extra liter %", &production.denseChancePerLiterPercent, 0, 10));
        markDirty(ImGuiMCP::SliderInt("Dense chance cap %", &production.denseChanceMaxPercent, 0, 100));
        markDirty(ImGuiMCP::SliderInt("Milk Self cancel key (DX)", &production.milkSelfCancelKey, 1, 255));
        ImGuiMCP::Text("57 = Space (Jump).");
        sliderDouble("Morph maximum (1 = 100%)", &production.morphMax, 0.0f, 5.0f, "%.2f");

        markDirty(ImGuiMCPComponents::ToggleButton(
            "Milk VFX (Milk FX preferred, Oninus fallback)",
            &production.milkVfxEnabled));

        ImGuiMCP::SeparatorText("Pregnancy");
        sliderDouble("Pregnancy production multiplier", &production.pregnancyProductionMultiplier, 0.0f, 5.0f, "%.2f");
        sliderDouble("Pregnancy bonus multiplier", &production.pregnancyProductionBonusMultiplier, 0.0f, 10.0f, "%.2f");
        markDirty(ImGuiMCPComponents::ToggleButton("Pregnancy limits growth", &production.pregnancyLimitGrowth));

        ImGuiMCP::SeparatorText("Quality (lifetime extracted)");
        auto& quality = OME::Config::Mutable().quality;
        sliderDouble("Quality base multiplier", &quality.baseMultiplier, 0.1f, 2.0f, "%.2f");
        sliderDouble("Quality per extracted liter", &quality.perLiter, 0.0f, 0.05f, "%.3f");
        sliderDouble("Quality max multiplier", &quality.maxMultiplier, 0.5f, 3.0f, "%.2f");
        markDirty(ImGuiMCPComponents::ToggleButton("Quality affects potency", &quality.affectsPotency));
        markDirty(ImGuiMCPComponents::ToggleButton("Quality affects price", &quality.affectsPrice));
        for (std::size_t i = 0; i < quality.tierLiters.size(); ++i) {
            char label[64];
            std::snprintf(label, sizeof(label), "Quality tier %zu liters", i + 1);
            markDirty(ImGuiMCP::SliderInt(label, &quality.tierLiters[i], 0, 500));
        }

        ImGuiMCP::SeparatorText("Bloodline progression");
        auto& bloodline = OME::Config::Mutable().bloodline;
        sliderDouble("Milk base liters per point", &bloodline.milkBaseLiters, 0.5f, 50.0f, "%.1f");
        sliderDouble("Seed base liters per point", &bloodline.semenBaseLiters, 0.5f, 50.0f, "%.1f");
        sliderDouble("Point cost growth percent", &bloodline.growthPercent, 0.0f, 100.0f, "%.0f");
        sliderDouble("Quality value weight", &bloodline.qualityWeight, 0.0f, 2.0f, "%.2f");
        sliderDouble("Perfect/dense value multiplier", &bloodline.denseMultiplier, 1.0f, 3.0f, "%.2f");
        sliderDouble("NPC tree cost multiplier", &bloodline.npcCostMultiplier, 0.1f, 10.0f, "%.2f");
        sliderDouble("NPC progress per produced liter", &bloodline.npcProductionProgressPerLiter, 0.0f, 5.0f, "%.2f");
        sliderDouble("NPC progress per sold liter", &bloodline.npcSaleProgressPerLiter, 0.0f, 5.0f, "%.2f");
        sliderDouble("NPC progress per sale gold", &bloodline.npcSaleProgressPerGold, 0.0f, 2.0f, "%.3f");
        ImGuiMCP::TextWrapped(
            "Each point costs base * (1 + growth/100)^earned. Quality and the "
            "Perfect tier increase the value of each extracted litre. NPC trees "
            "mix production and sale progress; independent maids spend points "
            "automatically and managed maids keep them for the player.");

        ImGuiMCP::Unindent();
        }
        ImGuiMCP::SeparatorText("Display");
        markDirty(ImGuiMCP::SliderInt("UI decimal places", &production.uiDecimalPlaces, 0, 3));
        saveFooter();
    }

    void __stdcall renderEconomy()
    {
        PageStyle style;
        auto& economy = OME::Config::Mutable().economy;

        ImGuiMCP::SeparatorText("NPC sales");
        markDirty(ImGuiMCP::SliderInt("NPC sale threshold percent", &economy.npcSaleThresholdPercent, 0, 100));
        sliderDouble("NPC sale fraction of fullness", &economy.npcSaleFractionOfFullness, 0.0f, 1.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("NPC sale cooldown hours", &economy.npcSaleCooldownHours, 0, 72));
        sliderDouble("Capacity litres per extra sale jar", &economy.npcSaleLitersPerExtraJar, 1.0f, 20.0f, "%.1f");
        sliderDouble("Skill/quality sale bonus percent", &economy.npcSaleSkillBonusPercent, 0.0f, 200.0f, "%.0f");
        sliderDouble("Unskilled sale floor percent", &economy.npcSaleSkillFloorPercent, 0.0f, 100.0f, "%.0f");
        sliderDouble("Sale volume variance percent", &economy.npcSaleVolumeVariancePercent, 0.0f, 90.0f, "%.0f");
        markDirty(ImGuiMCP::SliderInt("Semen sale threshold percent", &economy.npcSemenSaleThresholdPercent, 0, 100));
        sliderDouble("Semen sale fraction of fullness", &economy.npcSemenSaleFractionOfFullness, 0.0f, 1.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("Semen sale cooldown hours", &economy.npcSemenSaleCooldownHours, 0, 72));
        sliderDouble("NPC sale buyer radius", &economy.npcSaleRadius, 200.0f, 5000.0f, "%.0f");
        markDirty(ImGuiMCP::SliderInt("Fullness reduction per liter", &economy.fullnessReductionPerLiter, 0, 100));
        markDirty(ImGuiMCPComponents::ToggleButton("Exotic buyers include beasts", &economy.exoticBuyersIncludeBeasts));
        ImGuiMCP::SameLine();
        markDirty(ImGuiMCPComponents::ToggleButton("Exotic buyers include mod races", &economy.exoticBuyersIncludeModRaces));

        ImGuiMCP::SeparatorText("Player sales");
        markDirty(ImGuiMCPComponents::ToggleButton("Player sale uses inventory item", &economy.playerSaleUsesInventoryItem));
        ImGuiMCP::SameLine();
        markDirty(ImGuiMCPComponents::ToggleButton("Player sale uses dialog", &economy.playerSaleUsesDialog));

        if (ImGuiMCP::CollapsingHeader("Addiction, dialogue and consent")) {
            ImGuiMCP::Indent();
        ImGuiMCP::SeparatorText("Addiction");
        sliderDouble("Conversion production bonus percent", &economy.conversionBonusBasePercent, 0.0f, 50.0f, "%.1f");
        markDirty(ImGuiMCPComponents::ToggleButton("Conversion production bonus linear", &economy.conversionBonusLinear));
        sliderDouble("Addiction sale chance bonus", &economy.addictionSaleBonusPercent, 0.0f, 100.0f, "%.0f");
        sliderDouble("Addiction liters per level", &economy.addictionLitersPerLevel, 1.0f, 50.0f, "%.1f");

        auto& dialogue = OME::Config::Mutable().dialogue;
        ImGuiMCP::SeparatorText("Dialogue (Speech checks)");
        markDirty(ImGuiMCP::SliderInt("Milk base chance percent", &dialogue.milkBaseChancePercent, 0, 100));
        sliderDouble("Milk Speech scale", &dialogue.milkSpeechScale, 0.0f, 2.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("Milk fullness bonus percent", &dialogue.milkFullnessBonusPercent, 0, 100));
        markDirty(ImGuiMCP::SliderInt("Milk fail cooldown hours", &dialogue.milkFailCooldownHours, 0, 48));
        markDirty(ImGuiMCP::SliderInt("Sale base chance percent", &dialogue.saleBaseChancePercent, 0, 100));
        sliderDouble("Sale Speech scale", &dialogue.saleSpeechScale, 0.0f, 2.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("Sale fail cooldown hours", &dialogue.saleFailCooldownHours, 0, 48));
        markDirty(ImGuiMCP::SliderInt("Dense base chance percent", &dialogue.denseBaseChancePercent, 0, 100));
        sliderDouble("Dense Speech scale", &dialogue.denseSpeechScale, 0.0f, 2.0f, "%.2f");
        markDirty(ImGuiMCP::SliderInt("Dense fail cooldown hours", &dialogue.denseFailCooldownHours, 0, 48));
        markDirty(ImGuiMCP::SliderInt("Aggressive dialogue on failed force percent",
            &dialogue.forceFailAggressiveChancePercent, 0, 100));
        sliderDouble("Dialogue Speech value (proxy)", &dialogue.speechValue, 0.0f, 100.0f, "%.0f");
        ImGuiMCP::TextWrapped(
            "Social checks use vanilla Speech, Sneak, Illusion and One-Handed.");

        ImGuiMCP::SeparatorText("Consent (milking)");
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Enable consent checks", &dialogue.consentEnabled));
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Block milking in combat", &dialogue.consentCombatBlock));
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Relationship affects chance", &dialogue.consentRelationshipEnabled));
        sliderDouble("Recent milking window hours",
            &dialogue.consentRecentMilkingHours, 0.0f, 24.0f, "%.1f");
        sliderDouble("Recent milking penalty percent",
            &dialogue.consentRecentMilkingPenaltyPercent, 0.0f, 100.0f, "%.0f");
        sliderDouble("Arousal bonus percent",
            &dialogue.consentArousalBonusPercent, 0.0f, 50.0f, "%.0f");
        markDirty(ImGuiMCP::SliderInt("Arousal threshold percent",
            &dialogue.consentArousalThresholdPercent, 0, 100));
        ImGuiMCP::TextWrapped(
            "Combat blocks the scene; relationship, a recent milking and cached "
            "OSL arousal adjust the chance. Arousal is refreshed when the "
            "dialogue opens.");

        ImGuiMCP::SeparatorText("NPC -> player milk offers");
        markDirty(ImGuiMCPComponents::ToggleButton("Enable NPC offers", &dialogue.npcOfferPlayerEnabled));
        sliderDouble("Offer interval hours", &dialogue.npcOfferPlayerIntervalHours, 0.0f, 24.0f, "%.1f");
        sliderDouble("Offer radius", &dialogue.npcOfferPlayerRadius, 100.0f, 2000.0f, "%.0f");
        markDirty(ImGuiMCP::SliderInt("Minimum fullness percent", &dialogue.npcOfferPlayerMinFullnessPercent, 0, 100));
        sliderDouble("Offer units", &dialogue.npcOfferPlayerUnits, 10.0f, 200.0f, "%.0f");

        auto& addiction = OME::Config::Mutable().addiction;
        ImGuiMCP::SeparatorText("Addiction (milk)");
        sliderDouble("OME addiction gain multiplier (1.1 = 11%/Dense 33%)", &addiction.gainMultiplier, 0.0f, 10.0f, "%.2f");
        sliderDouble("OME addiction decay percent per day", &addiction.decayPercentPerDay, 0.0f, 100.0f, "%.1f");
        markDirty(ImGuiMCPComponents::ToggleButton("Player cannot refuse above threshold", &addiction.playerCompulsionEnabled));
        markDirty(ImGuiMCP::SliderInt("Player compulsion threshold percent", &addiction.playerCompulsionThresholdPercent, 0, 100));
        sliderDouble("Player compulsion dose units", &addiction.playerCompulsionDoseUnits, 0.0f, 500.0f, "%.0f");
        ImGuiMCP::TextWrapped(
            "OME tracks milk addiction internally; no external addiction mod is required.");

        ImGuiMCP::SeparatorText("Withdrawal");
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Enable milk withdrawal", &addiction.withdrawalEnabled));
        markDirty(ImGuiMCP::SliderInt("Withdrawal threshold percent",
            &addiction.withdrawalThresholdPercent, 0, 100));
        sliderDouble("Hours without milk before withdrawal",
            &addiction.withdrawalAfterHours, 0.0f, 168.0f, "%.1f");
        sliderDouble("Speech penalty at full severity",
            &addiction.withdrawalSpeechPenalty, 0.0f, 50.0f, "%.0f");
        sliderDouble("Sale/check penalty at full severity",
            &addiction.withdrawalSalePenaltyPercent, 0.0f, 50.0f, "%.0f");
        sliderDouble("Craving notice interval hours",
            &addiction.withdrawalNoticeHours, 1.0f, 48.0f, "%.1f");
        ImGuiMCP::TextWrapped(
            "Withdrawal is driven by OME's internal milk addiction and the time since the last milk dose.");
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            const double withdrawal = OME::Withdrawal::Percent(player);
            if (withdrawal > 0.0) {
                ImGuiMCP::Text(
                    "Withdrawal active: %.0f%% | Speech -%.0f | dialogue -%.0f pts",
                    withdrawal, OME::Withdrawal::SpeechPenalty(player),
                    OME::Withdrawal::PenaltyPercent(player));
            } else {
                ImGuiMCP::Text("Withdrawal: inactive");
            }
        }
        ImGuiMCP::TextWrapped(
            "Withdrawal starts above the threshold when no milk has been drunk "
            "for the configured hours. Drinking milk clears it immediately; "
            "reaching 0 addiction also removes the penalties.");

        ImGuiMCP::Unindent();
        }
        ImGuiMCP::SeparatorText("Fill Her Up retention");
        sliderDouble("FHU boost per retained unit", &economy.fhuBoostPerUnit, 0.0f, 1.0f, "%.3f");
        sliderDouble("FHU maximum boost percent", &economy.fhuMaxBoostPercent, 0.0f, 200.0f, "%.0f");

        ImGuiMCP::SeparatorText("OStim dose producer");
        markDirty(ImGuiMCPComponents::ToggleButton("OStim: semen jar extraction", &economy.ostimSemenJarExtraction));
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

    void __stdcall renderTraits()
    {
        PageStyle style;
        auto* player = RE::PlayerCharacter::GetSingleton();

        ImGuiMCP::SeparatorText("Player traits");
        if (!OME::Features::SecondaryEnabled()) {
            ImGuiMCP::TextWrapped(
                "Traits, bloodline and management are disabled in this "
                "Core-only install. Enable the secondary-features marker to "
                "use the 52-trait catalog.");
        } else {
            const auto info = player ?
                                  OME::State::InspectTraits(
                                      player->GetFormID()) :
                                  OME::State::TraitInfo{};
            ImGuiMCP::Text("Active traits: %d",
                OME::Traits::Count(info.traits));
            ImGuiMCP::TextWrapped("%s",
                OME::Traits::Summary(info.traits).empty() ?
                    "None yet. Convert a Milk Maid or max a bloodline capstone." :
                    OME::Traits::Summary(info.traits).c_str());
            if (ImGuiMCP::CollapsingHeader("Active trait details")) {
                ImGuiMCP::Indent();
                const auto details = OME::Traits::Details(info.traits);
                ImGuiMCP::TextWrapped("%s",
                    details.empty() ? "No active traits." : details.c_str());
                ImGuiMCP::Unindent();
            }
            if (player && ImGuiMCP::Button("Grant next 64-bit trait (debug)")) {
                const auto result = grantExpansionTrait(player);
                std::snprintf(g_debugStatus, sizeof(g_debugStatus), "%s",
                    result.c_str());
            }
            if (g_debugStatus[0] != '\0') {
                ImGuiMCP::TextWrapped("%s", g_debugStatus);
            }
        }

        ImGuiMCP::SeparatorText("Trait catalog");
        ImGuiMCP::TextWrapped(
            "Permanent Milk Maids roll 1-3 traits on conversion. Maxing a "
            "bloodline capstone grants its linked trait: Overflow -> Resilient, "
            "Dense Promise -> Milky, Merchant's Favor -> Silver Tongue. Genetic "
            "and mutation traits only scale the OME morph layer.");

        const auto traitLine = [](const OME::Traits::Info& a_trait) {
            ImGuiMCP::Text("%s (%s, %s)", a_trait.name,
                OME::Traits::RarityName(a_trait.rarity).data(),
                OME::Traits::OriginName(a_trait.origin).data());
            ImGuiMCP::TextWrapped("  %s", a_trait.description);
        };

        if (ImGuiMCP::CollapsingHeader("64-bit expansion (22 traits)",
                ImGuiMCP::ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGuiMCP::Indent();
            for (const auto& trait : OME::Traits::All()) {
                if (trait.bit >= (std::uint64_t{ 1 } << 30)) {
                    traitLine(trait);
                }
            }
            ImGuiMCP::Unindent();
        }

        constexpr std::array<OME::Traits::Origin, 6> kOrigins{
            OME::Traits::Origin::Production,
            OME::Traits::Origin::Social,
            OME::Traits::Origin::Genetic,
            OME::Traits::Origin::Mutation,
            OME::Traits::Origin::Racial,
            OME::Traits::Origin::Bloodline
        };
        for (const auto origin : kOrigins) {
            if (!ImGuiMCP::CollapsingHeader(
                    OME::Traits::OriginName(origin).data())) {
                continue;
            }
            ImGuiMCP::Indent();
            for (const auto& trait : OME::Traits::All()) {
                if (trait.origin == origin &&
                    trait.bit < (std::uint64_t{ 1 } << 30)) {
                    traitLine(trait);
                }
            }
            ImGuiMCP::Unindent();
        }
        saveFooter();
    }

    void __stdcall renderMarket()
    {
        PageStyle style;
        auto& economy = OME::Config::Mutable().economy;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto now = OME::State::CurrentGameTime();
        const auto city = OME::Market::FromLocation(
            player ? OME::Management::LocationName(player) : "Unknown");

        ImGuiMCP::SeparatorText("Current market");
        ImGuiMCP::Text(
            "%s | price x%.2f | supply -%.0f%% | milk demand %+.0f%% | seed demand %+.0f%%",
            OME::Market::CityName(city),
            OME::Market::PriceMultiplier(city),
            (std::max)(0.0,
                (1.0 - OME::Market::SaturationMultiplier(city, now)) * 100.0),
            OME::Market::DemandTrend(city, true, now),
            OME::Market::DemandTrend(city, false, now));
        ImGuiMCP::TextWrapped(
            "City wealth, recent sales and the seven-day demand wave all feed "
            "the final price. Selling a lot in one hold lowers its price until "
            "the supply recovers.");
        if (ImGuiMCP::Button("Reset market saturation")) {
            OME::State::ResetMarket();
            std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                "Market saturation reset");
        }

        ImGuiMCP::SeparatorText("Nine holds");
        if (ImGuiMCP::CollapsingHeader("City board",
                ImGuiMCP::ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGuiMCP::Indent();
            constexpr std::array<OME::Market::City, 9> kCities{
                OME::Market::City::Whiterun,
                OME::Market::City::Solitude,
                OME::Market::City::Windhelm,
                OME::Market::City::Riften,
                OME::Market::City::Markarth,
                OME::Market::City::Falkreath,
                OME::Market::City::Dawnstar,
                OME::Market::City::Winterhold,
                OME::Market::City::Morthal
            };
            for (const auto cityEntry : kCities) {
                const double supply = (std::max)(0.0,
                    (1.0 - OME::Market::SaturationMultiplier(cityEntry, now)) *
                        100.0);
                ImGuiMCP::Text(
                    "%-11s  x%.2f  supply -%3.0f%%  milk %+4.0f%%  seed %+4.0f%%",
                    OME::Market::CityName(cityEntry),
                    OME::Market::PriceMultiplier(cityEntry), supply,
                    OME::Market::DemandTrend(cityEntry, true, now),
                    OME::Market::DemandTrend(cityEntry, false, now));
            }
            ImGuiMCP::Unindent();
        }

        ImGuiMCP::SeparatorText("Market saturation");
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Enable recent-sale saturation", &economy.marketSaturationEnabled));
        sliderDouble("Price penalty per liter sold",
            &economy.marketSaturationPenaltyPerLiterPercent, 0.0f, 5.0f, "%.2f");
        sliderDouble("Maximum price penalty percent",
            &economy.marketSaturationMaxPenaltyPercent, 0.0f, 100.0f, "%.0f");
        sliderDouble("Recovery hours",
            &economy.marketSaturationRecoveryHours, 1.0f, 720.0f, "%.0f");

        if (ImGuiMCP::CollapsingHeader("Advanced market tuning")) {
            ImGuiMCP::Indent();
            sliderDouble("Jar liters per jar", &economy.jarLitersPerJar,
                0.1f, 5.0f, "%.2f");
            markDirty(ImGuiMCP::SliderInt("Cut talk cooldown hours",
                &economy.cutTalkCooldownHours, 0, 72));
            markDirty(ImGuiMCP::SliderInt("Work talk cooldown hours",
                &economy.workTalkCooldownHours, 0, 168));
            markDirty(ImGuiMCP::SliderInt("Reward gold cost",
                &economy.rewardGoldCost, 0, 500));
            sliderDouble("Scold refusal reduction",
                &economy.scoldRefusalReduction, 0.0f, 1.0f, "%.2f");
            sliderDouble("Scold sales skill loss",
                &economy.scoldVendorSkillLoss, 0.0f, 20.0f, "%.1f");
            sliderDouble("Reward refusal reduction",
                &economy.rewardRefusalReduction, 0.0f, 1.0f, "%.2f");
            sliderDouble("Reward sales skill gain",
                &economy.rewardVendorSkillGain, 0.0f, 20.0f, "%.1f");

            ImGuiMCP::SeparatorText("NPC purchase chance");
            markDirty(ImGuiMCP::SliderInt("Purchase base chance percent",
                &economy.npcPurchaseBaseChancePercent, 0, 100));
            sliderDouble("Purchase vendor skill scale",
                &economy.npcPurchaseVendorSkillScale, 0.0f, 2.0f, "%.2f");
            sliderDouble("Purchase player Speech scale",
                &economy.npcPurchasePlayerSpeechScale, 0.0f, 2.0f, "%.2f");
            sliderDouble("Purchase trend range percent",
                &economy.npcPurchaseTrendRangePercent, 0.0f, 100.0f, "%.0f");
            markDirty(ImGuiMCP::SliderInt("Purchase trend period hours",
                &economy.npcPurchaseTrendPeriodHours, 24, 720));
            sliderDouble("Purchase quality bonus per tier",
                &economy.npcPurchaseQualityBonusPerTier, 0.0f, 20.0f, "%.1f");
            markDirty(ImGuiMCP::SliderInt("Purchase fail cooldown hours",
                &economy.npcPurchaseFailCooldownHours, 0, 72));
            sliderDouble("Vendor skill gain per sale",
                &economy.npcVendorSkillGainPerSale, 0.0f, 10.0f, "%.1f");
            markDirty(ImGuiMCP::SliderInt("Vendor skill max",
                &economy.npcVendorSkillMax, 1, 100));

            ImGuiMCP::SeparatorText("Vendor price multipliers");
            sliderDouble("Alchemist", &economy.vendorPriceAlchemist,
                0.0f, 2.0f, "%.2f");
            sliderDouble("Innkeeper", &economy.vendorPriceInnkeeper,
                0.0f, 2.0f, "%.2f");
            sliderDouble("Food vendor", &economy.vendorPriceFood,
                0.0f, 2.0f, "%.2f");
            sliderDouble("General goods", &economy.vendorPriceGeneral,
                0.0f, 2.0f, "%.2f");
            sliderDouble("Fletcher", &economy.vendorPriceFletcher,
                0.0f, 2.0f, "%.2f");
            sliderDouble("Tailor", &economy.vendorPriceTailor,
                0.0f, 2.0f, "%.2f");
            sliderDouble("Blacksmith", &economy.vendorPriceBlacksmith,
                0.0f, 2.0f, "%.2f");
            sliderDouble("Caravan", &economy.vendorPriceCaravan,
                0.0f, 2.0f, "%.2f");
            ImGuiMCP::Unindent();
        }
        saveFooter();
    }

    void __stdcall renderManagement()
    {
        PageStyle style;
        ImGuiMCP::SeparatorText("Managed Milk Maids");
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (player) {
            const auto city = OME::Market::FromLocation(
                OME::Management::LocationName(player));
            const auto now = OME::State::CurrentGameTime();
            ImGuiMCP::Text(
                "Market: %s | price x%.2f | supply -%.0f%% | milk demand %+.0f%% | seed demand %+.0f%%",
                OME::Market::CityName(city),
                OME::Market::PriceMultiplier(city),
                (1.0 - OME::Market::SaturationMultiplier(city, now)) * 100.0,
                OME::Market::DemandTrend(city, true, now),
                OME::Market::DemandTrend(city, false, now));
        }

        const auto entries = OME::Management::ListManaged();
        if (entries.empty()) {
            ImGuiMCP::TextWrapped(
                "No managed Milk Maids. Use the Manage dialogue option on a Milk Maid to recruit her.");
        } else {
            for (const auto& entry : entries) {
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(entry.formID);
                const char* rawName = actor ? actor->GetDisplayFullName() : nullptr;
                const char* name = rawName && *rawName ? rawName : "Unknown NPC";
                const char* location = entry.location.empty() ?
                                           "Unassigned" :
                                           entry.location.c_str();
                ImGuiMCP::PushID(static_cast<int>(entry.formID));
                ImGuiMCP::Text("%s | %s%s | %d gold pending", name, location,
                    entry.follower ? " (follower)" : "",
                    static_cast<int>(entry.pendingGold));
                ImGuiMCP::Text("Contract: %s | refusal %d%%",
                    entry.contractType == 1 ? "Slavery" : "Standard",
                    static_cast<int>(entry.refusalChance * 100.0 + 0.5));
                ImGuiMCP::Text("Sales skill: %d | morale: %d%%",
                    entry.vendorSkill,
                    static_cast<int>(std::lround(entry.morale)));
                if (actor) {
                    const double withdrawal = OME::Withdrawal::Percent(actor);
                    if (withdrawal > 0.0) {
                        ImGuiMCP::Text(
                            "Withdrawal: %.0f%% | purchase chance -%.0f pts",
                            withdrawal, OME::Withdrawal::PenaltyPercent(actor));
                    }
                    const double consent = OME::Consent::ChanceModifier(actor);
                    if (consent > 0.5 || consent < -0.5) {
                        ImGuiMCP::Text("Consent modifier: %+.0f pts", consent);
                    }
                }
                const auto city = OME::Market::FromLocation(
                    entry.location.empty() ? "Unknown" : entry.location);
                const auto cityNow = OME::State::CurrentGameTime();
                ImGuiMCP::Text(
                    "Market: %s | price x%.2f | supply -%.0f%% | milk %+.0f%% | seed %+.0f%%",
                    OME::Market::CityName(city),
                    OME::Market::PriceMultiplier(city),
                    (1.0 - OME::Market::SaturationMultiplier(city, cityNow)) * 100.0,
                    OME::Market::DemandTrend(city, true, cityNow),
                    OME::Market::DemandTrend(city, false, cityNow));
                if (entry.quotaLiters > 0) {
                    ImGuiMCP::Text("Quota: %.1f / %d L sold today",
                        entry.quotaSold, entry.quotaLiters);
                } else {
                    ImGuiMCP::Text("Quota: off");
                }
                const auto traitText = OME::Traits::RaritySummary(entry.traits);
                if (!traitText.empty()) {
                    ImGuiMCP::Text("Traits: %s", traitText.c_str());
                    const auto traitDetails = OME::Traits::Details(entry.traits);
                    if (!traitDetails.empty()) {
                        ImGuiMCP::Indent();
                        ImGuiMCP::TextWrapped("%s", traitDetails.c_str());
                        ImGuiMCP::Unindent();
                    }
                }
                ImGuiMCP::BeginDisabled(actor == nullptr);
                if (ImGuiMCP::Button("Collect")) {
                    const auto outcome = OME::Management::TryCollect(actor);
                    SKSE::log::info(
                        "OME: MCM collected {} gold from {:08X} (result {})",
                        outcome.gold, entry.formID,
                        static_cast<int>(outcome.result));
                }
                ImGuiMCP::EndDisabled();
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Release")) {
                    OME::Management::Release(entry.formID);
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Terms")) {
                    (void)OME::Management::CycleContract(entry.formID);
                }
                ImGuiMCP::SameLine();
                if (ImGuiMCP::Button("Post here")) {
                    (void)OME::Management::AssignHere(entry.formID);
                }
                ImGuiMCP::PopID();
            }
        }

        ImGuiMCP::SeparatorText("Trait genetics");
        ImGuiMCP::TextWrapped(
            "Each permanent Milk Maid rolls 1-3 unique traits from 52. Genetic "
            "and mutation traits scale only the OME morph contribution, so they "
            "stack with RaceMenu presets. Futa Bloom stays latent unless the "
            "maid wears futa anatomy. Maxing a bloodline capstone grants its "
            "linked trait (Overflow: Resilient, Dense: Milky, Favor: Silver Tongue).");
        if (ImGuiMCP::CollapsingHeader("Trait catalog")) {
            for (const auto& trait : OME::Traits::All()) {
                ImGuiMCP::TextWrapped("- %s (%s, %s): %s",
                    trait.name,
                    OME::Traits::RarityName(trait.rarity).data(),
                    OME::Traits::OriginName(trait.origin).data(),
                    trait.description);
            }
        }

        ImGuiMCP::SeparatorText("Share");
        ImGuiMCP::TextWrapped(
            "Maids keep the rest of each sale; you accrue your cut. A slavery contract raises your cut but also the chance she refuses to hand it over.");
        ImGuiMCP::TextWrapped(
            "Cut = 35% + 5% per quality tier + 0.3% per best social skill point; Charismatic adds +10 points, capped at 75%. Slavery adds +20 points, capped at 90%.");
        ImGuiMCP::TextWrapped(
            "Collect from the maid or this page. A refusal leaves the money with her; talk to her about your cut. OK means she keeps the money and is more likely to refuse next time.");
        if (const int best = OME::Management::BestManagementSkill(); best >= 0) {
            ImGuiMCP::Text("Best social skill: %d", best);
        }
        ImGuiMCP::TextWrapped(
            "Post here sets the contract venue to the player's current location; the NPC's AI route is not moved.");
        ImGuiMCP::TextWrapped(
            "Release discards any uncollected share; Collect first.");
        ImGuiMCP::TextWrapped(
            "Recruit: Persuasion 75, or 50 if converted by deception. Honest/forced keep 75.");
        ImGuiMCP::TextWrapped(
            "Only an actual Milk Maid can be recruited.");
    }

    void __stdcall renderBloodline()
    {
        PageStyle style;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            ImGuiMCP::Text("No player loaded.");
            return;
        }

        OME::Bloodline::SyncPlayer(player);
        const auto kind = OME::Bloodline::DetectKind(player);
        const auto race = OME::Bloodline::DetectRace(player);
        const auto sex = OME::Bloodline::DetectSex(player);
        const auto nodes = OME::Bloodline::PlayerNodes();
        const auto maleNodes = OME::Bloodline::PlayerMaleNodes();
        const int  points = OME::Bloodline::PlayerPoints();
        const int  semenPoints = OME::Bloodline::PlayerSemenPoints();
        const auto fullState = OME::State::Find(player->GetFormID());
        const auto femaleRanks = OME::Bloodline::EffectiveRanks(nodes,
            fullState ? fullState->bloodlineRanks : 0,
            OME::Bloodline::NodeSex::Female);
        const auto maleRanks = OME::Bloodline::EffectiveRanks(maleNodes,
            fullState ? fullState->bloodlineMaleRanks : 0,
            OME::Bloodline::NodeSex::Male);
        const int  femaleEarned = OME::Bloodline::EffectiveEarned(nodes, points,
            fullState ? fullState->bloodlineEarned : 0,
            OME::Bloodline::NodeSex::Female);
        const int  maleEarned = OME::Bloodline::EffectiveEarned(maleNodes,
            semenPoints, fullState ? fullState->bloodlineSemenEarned : 0,
            OME::Bloodline::NodeSex::Male);
        const bool magelight = OME::Magelight::IsRegistered();

        ImGuiMCP::SeparatorText("Current bloodline");
        ImGuiMCP::Text("Bloodline: %s | Race: %s | Sex: %s",
            OME::Bloodline::KindLabel(kind).c_str(),
            OME::Bloodline::RaceName(race),
            OME::Bloodline::SexLabel(sex).c_str());
        ImGuiMCP::Text("Milk Maid level: %d | points: %d | next %.1f L | progress %.1f L",
            femaleEarned, points, OME::Bloodline::NextMilkPointCost(femaleEarned),
            OME::Bloodline::PlayerProgress());
        ImGuiMCP::Text("Seed level: %d | points: %d | next %.1f L | progress %.1f L",
            maleEarned, semenPoints, OME::Bloodline::NextSemenPointCost(maleEarned),
            OME::Bloodline::PlayerSemenProgress());
        ImGuiMCP::Text("Magelight tree page: %s",
            magelight ? "registered" : "NOT AVAILABLE");
        ImGuiMCP::TextWrapped(
            "The bloodline tree is a gameplay UI, not a settings page. It is "
            "only available through Magelight (launcher entry or F11). This "
            "MCM page is status/debug data only and cannot unlock nodes.");
        if (!magelight) {
            ImGuiMCP::TextWrapped(
                "Magelight UI is required to access the trees. Install/load "
                "Magelight and enable its OMilk Economy page.");
        }

        ImGuiMCP::SeparatorText("Tree state (debug)");
        for (int tree = 0; tree < 2; ++tree) {
            const auto nodeSex = tree == 0 ?
                                     OME::Bloodline::NodeSex::Female :
                                     OME::Bloodline::NodeSex::Male;
            const auto mask = tree == 0 ? nodes : maleNodes;
            const auto rankPack = tree == 0 ? femaleRanks : maleRanks;
            const char* treeName = tree == 0 ? "Milk" : "Seed";
            for (int row = 1; row <= 6; ++row) {
                bool any = false;
                for (const auto& node : OME::Bloodline::Nodes()) {
                    if (node.kind != kind || node.sex != nodeSex ||
                        node.row != row) {
                        continue;
                    }
                    if (!any) {
                        ImGuiMCP::SeparatorText(
                            std::format("{} â€” Row {}", treeName, row).c_str());
                        any = true;
                    }
                    const int nodeRank = OME::Bloodline::RankOfNode(
                        node, rankPack);
                    const bool unlocked = nodeRank > 0;
                    const bool hasPrereq = node.prerequisite == OME::Bloodline::kNone ||
                                           (mask & node.prerequisite) != 0;
                    const int gateLevel = node.requiredLevel > 0 ?
                                              (std::max)(1, node.requiredLevel / 4) :
                                              0;
                    const int currentLevel =
                        node.sex == OME::Bloodline::NodeSex::Male ?
                            maleEarned :
                            femaleEarned;
                    const bool levelOk = gateLevel <= 0 ||
                                         currentLevel >= gateLevel;
                    const auto localizedName = OME::Bloodline::NodeName(node);
                    const auto localizedEffect =
                        OME::Bloodline::NodeEffectText(node, nodeRank);
                    ImGuiMCP::Text("%s [Rank %d/%d]", localizedName.c_str(),
                        nodeRank, node.maxRank);
                    ImGuiMCP::Indent();
                    ImGuiMCP::TextWrapped("%s",
                        OME::Bloodline::NodeDescription(node).c_str());
                    ImGuiMCP::Text("Current: %s", localizedEffect.c_str());
                    if (gateLevel > 0) {
                        ImGuiMCP::Text("Requires Milk Maid level %d (current %d)",
                            gateLevel, currentLevel);
                    } else {
                        ImGuiMCP::Text("No level requirement");
                    }
                    ImGuiMCP::Text("Prerequisite: %s | Level gate: %s | Cost: %d",
                        hasPrereq ? "ok" : "pending",
                        levelOk ? "ok" : "pending",
                        node.cost);
                    ImGuiMCP::Unindent();
                }
            }
        }

        ImGuiMCP::SeparatorText("NPC bloodline and race traits");
        ImGuiMCP::TextWrapped(
            "NPC Milk Maids can roll vampire/werewolf bloodline traits (one is "
            "guaranteed) and one matching racial trait with a probability, not "
            "as a forced trait. Reroll initial/rule maids to generate the new "
            "pool on an existing save.");
    }

    void __stdcall renderIntegrations()
    {
        PageStyle style;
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
                } else if (definition.id == OME::Integrations::ID::UIHOLD) {
                    ImGuiMCP::Text(detected ? "[detected, UI theme]" :
                                              "[not installed]");
                } else if (detected) {
                    ImGuiMCP::Text("[detected, inactive]");
                } else {
                    ImGuiMCP::Text("[not installed]");
                }
            }
            ImGuiMCP::Text("Active: %zu / declared %zu",
                OME::Integrations::ActiveCount(),
                OME::Config::Get().integrations.optionalPlugins.size());
            const bool uihold = OME::Integrations::IsDetected(
                OME::Integrations::ID::UIHOLD);
            ImGuiMCP::TextWrapped(
                uihold ?
                    "UIHOLD detected: the Magelight panel uses the Hold-coherent "
                    "palette and the MCM/UIHOLD settings bridge is available. "
                    "Pick UIHOLD's SMF menu style in its own options to theme "
                    "this settings menu." :
                    "UIHOLD not detected: the normal Magelight palette and SMF "
                    "settings menu are used. UIHOLD is optional.");
            ImGuiMCP::Unindent();
        }

        ImGuiMCP::SeparatorText("OStim");
        markDirty(ImGuiMCPComponents::ToggleButton("OStim: no furniture", &integrations.ostimNoFurniture));
        ImGuiMCP::SameLine();
        markDirty(ImGuiMCPComponents::ToggleButton("OStim: no auto mode", &integrations.ostimNoAutoMode));
        ImGuiMCP::Text("Minimum version: %s", integrations.ostimMinVersion.c_str());

        ImGuiMCP::SeparatorText("Fill Her Up (retention)");
        const bool fhuActive = OME::Integrations::IsActive(OME::Integrations::ID::FHU);
        ImGuiMCP::Text("Status: %s", fhuActive ? "active" : "inactive");
        markDirty(ImGuiMCP::SliderInt("Poll interval (seconds)", &integrations.fhuPollSeconds, 2, 300));
        if (fhuActive) {
            ImGuiMCP::Text("Retained total: %.1f", OME::Fhu::TotalCum());
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                ImGuiMCP::Text("Production bonus: %.1f%%", OME::Fhu::BonusFor(player) * 100.0);
            }
        }

        ImGuiMCP::SeparatorText("Extraction API (armor/machine)");
        auto& extraction = OME::Config::Mutable().extraction;
        ImGuiMCP::TextWrapped(
            "Explicit addons can always call OME_ExtractMilk/Semen or the "
            "Papyrus ExtractMilk/ExtractSemen natives. Keyword detection is "
            "optional: armor or a machine reference carrying one of the "
            "configured keywords can use ExtractFromArmor or enable the auto "
            "tick below.");
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Auto-extract from worn keyword armor", &extraction.armorAutoEnabled));
        sliderDouble("Auto-extract interval (game hours)",
            &extraction.armorIntervalHours, 0.01f, 24.0f, "%.2f");
        sliderDouble("Auto-extract units per tick",
            &extraction.armorUnitsPerTick, 0.0f, 500.0f, "%.0f");
        ImGuiMCP::Text("Milk keywords: %s",
            [&] {
                static std::string list;
                list.clear();
                for (const auto& keyword : extraction.milkKeywords) {
                    if (!list.empty()) list += ", ";
                    list += keyword;
                }
                return list.empty() ? "(none)" : list.c_str();
            }());
        ImGuiMCP::Text("Semen keywords: %s",
            [&] {
                static std::string list;
                list.clear();
                for (const auto& keyword : extraction.semenKeywords) {
                    if (!list.empty()) list += ", ";
                    list += keyword;
                }
                return list.empty() ? "(none)" : list.c_str();
            }());
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            ImGuiMCP::Text("Player wearing milk extractor: %s",
                OME::Extraction::IsWearingExtractor(player, false) ? "yes" : "no");
            ImGuiMCP::Text("Player wearing semen extractor: %s",
                OME::Extraction::IsWearingExtractor(player, true) ? "yes" : "no");
        }
        ImGuiMCP::TextWrapped(
            "Keywords are matched by EditorID; edit "
            "extraction.milkKeywords/semenKeywords in settings.json to support "
            "custom armor or machine mods.");

        ImGuiMCP::SeparatorText("Controller (XInput / Gamepad++)");
        auto& controller = OME::Config::Mutable().controller;
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Enable controller shortcuts", &controller.enabled));
        sliderDouble("Controller extract units",
            &controller.extractUnits, 0.0f, 500.0f, "%.0f");
        markDirty(ImGuiMCPComponents::ToggleButton(
            "Extract semen too (futa)", &controller.extractSemen));
        ImGuiMCP::TextWrapped(
            "Default chord: LB + Y Milk Self, LB + X extract, LB + B sell, "
            "LB + A manage. Offers and message boxes use Skyrim's native "
            "gamepad navigation. In the MCM, XInput feeds ImGui navigation "
            "(D-pad/A/B/LB/RB) when SMF has not enabled its own mapping. "
            "Button masks live in settings.json under controller.* (XInput "
            "values; 0 disables an action).");
        ImGuiMCP::Text(
            "Masks: modifier 0x%04X | milk 0x%04X | extract 0x%04X | sell 0x%04X | manage 0x%04X",
            controller.modifierButton, controller.milkSelfButton,
            controller.extractButton, controller.sellButton,
            controller.manageButton);
        if (ImGuiMCP::CollapsingHeader("Button masks (XInput)")) {
            ImGuiMCP::Indent();
            auto mask = [&](const char* label, int* value) {
                int local = *value;
                if (ImGuiMCP::InputInt(label, &local, 1, 100)) {
                    *value = (std::clamp)(local, 0, 0xFFFF);
                    markDirty(true);
                }
            };
            mask("Modifier", &controller.modifierButton);
            mask("Milk Self", &controller.milkSelfButton);
            mask("Extract", &controller.extractButton);
            mask("Sell", &controller.sellButton);
            mask("Manage", &controller.manageButton);
            if (ImGuiMCP::Button("Reset controller defaults")) {
                controller.modifierButton = 0x0100;
                controller.milkSelfButton = 0x8000;
                controller.extractButton = 0x4000;
                controller.sellButton = 0x2000;
                controller.manageButton = 0x1000;
                controller.extractUnits = 10.0;
                controller.extractSemen = true;
                markDirty(true);
            }
            ImGuiMCP::Unindent();
        }
        saveFooter();
    }

    void __stdcall renderLanguage()
    {
        PageStyle style;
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
        PageStyle style;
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

        ImGuiMCP::SeparatorText("Storage");
        {
            const auto user = OME::Config::Directory();
            const auto data = OME::Config::DataDirectory();
            const auto source = OME::Config::SourcePath();
            const auto statePath = OME::State::FilePath();
            ImGuiMCP::TextWrapped("User data: %s",
                user ? user->string().c_str() : "(not available)");
            ImGuiMCP::TextWrapped("Packaged defaults: %s",
                data ? data->string().c_str() : "(not available)");
            ImGuiMCP::TextWrapped("Settings: %s (v%d)",
                source.empty() ? "built-in defaults" : source.string().c_str(),
                OME::Config::SchemaVersion());
            ImGuiMCP::TextWrapped("State: %s (v%d)",
                statePath ? statePath->string().c_str() : "(not available)",
                OME::State::SchemaVersion());
            const bool settingsBackup = !source.empty() &&
                std::filesystem::exists(source.parent_path() / "settings.json.bak");
            const bool stateBackup = statePath &&
                std::filesystem::exists(statePath->parent_path() / "state.json.bak");
            ImGuiMCP::Text("Backups: settings %s | state %s",
                settingsBackup ? "yes" : "no",
                stateBackup ? "yes" : "no");
        }

        ImGuiMCP::SeparatorText("Player");
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            if (const auto state = OME::State::Find(player->GetFormID()); state) {
                const double capacity =
                    OME::Engine::CapacityUnits(state->totalProducedUnits);
                const double semenCapacity =
                    OME::Engine::SemenCapacityUnits(state->totalSemenProducedUnits);
                ImGuiMCP::Text("Milk: %.1f / %.1f u | semen: %.1f / %.1f u",
                    state->fullnessUnits, capacity,
                    state->semenUnits, semenCapacity);
                ImGuiMCP::Text(
                    "Addiction: %.1f%% | withdrawal: %.0f%% | Speech -%.0f",
                    state->milkAddiction * 100.0,
                    OME::Withdrawal::Percent(player),
                    OME::Withdrawal::SpeechPenalty(player));
                ImGuiMCP::Text("Traits (%d): %s",
                    OME::Traits::Count(state->traits),
                    OME::Traits::Summary(state->traits).c_str());
            } else {
                ImGuiMCP::Text("No player state yet.");
            }
        }

        ImGuiMCP::SeparatorText("Tick");
        const auto tick = OME::Driver::GetTickStats();
        ImGuiMCP::Text(
            "Last: %.2f ms | %zu advanced | %zu catch-up queued | game h %.2f",
            tick.lastTickMs, tick.lastAdvanced, tick.catchupQueued,
            tick.lastGameTime);

        ImGuiMCP::SeparatorText("Integrations");
        ImGuiMCP::Text("Active: %zu / declared %zu",
            OME::Integrations::ActiveCount(),
            OME::Config::Get().integrations.optionalPlugins.size());
        for (const auto& definition : OME::Integrations::Definitions) {
            const bool active = OME::Integrations::IsActive(definition.id);
            const bool detected = OME::Integrations::IsDetected(definition.id);
            ImGuiMCP::Text("%s: %s", std::string(definition.name).c_str(),
                active ? "active" :
                detected ? "detected (disabled)" : "missing");
        }

        ImGuiMCP::SeparatorText("State");
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("Tracked actors: %zu", OME::State::ActorCount());
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("State folder: %s", OME::State::SaveName().c_str());
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("State dirty: %s", OME::State::IsDirty() ? "yes" : "no");
        ImGuiMCP::Bullet();
        ImGuiMCP::Text("Write mode: %s",
            OME::State::GetWriteMode() == OME::State::WriteMode::Immediate ?
                "immediate" : "dirty");

        ImGuiMCP::SeparatorText("Actions");
        if (ImGuiMCP::Button("Export debug snapshot")) {
            const auto path = OME::DebugReport::WriteSnapshot();
            if (path) {
                std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                    "Snapshot written: %s", path->string().c_str());
            } else {
                std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                    "Snapshot failed; see SKSE.log");
            }
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button("Write state.json now")) {
            OME::State::Save(true);
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button("Reset market saturation")) {
            OME::State::ResetMarket();
            std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                "Market saturation reset");
        }

        ImGuiMCP::SeparatorText("Cure debug");
        auto* debugData = RE::TESDataHandler::GetSingleton();
        auto* debugPlayer = RE::PlayerCharacter::GetSingleton();
        if (ImGuiMCP::Button("Give self cure tome")) {
            if (debugData && debugPlayer) {
                if (auto* book = debugData->LookupForm<RE::TESObjectBOOK>(
                        0x35CB, "OMilkEconomy.esp")) {
                    debugPlayer->AddObjectToContainer(book, nullptr, 1, nullptr);
                    std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                        "Added Spell Tome: Cleanse Milk Maid");
                }
            }
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button("Give NPC cure tome")) {
            if (debugData && debugPlayer) {
                if (auto* book = debugData->LookupForm<RE::TESObjectBOOK>(
                        0x35DB, "OMilkEconomy.esp")) {
                    debugPlayer->AddObjectToContainer(book, nullptr, 1, nullptr);
                    std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                        "Added Spell Tome: Cleanse Milk Maid (Other)");
                }
            }
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button("Give cure potion")) {
            if (debugData && debugPlayer) {
                if (auto* potion = debugData->LookupForm<RE::AlchemyItem>(
                        0x35CC, "OMilkEconomy.esp")) {
                    debugPlayer->AddObjectToContainer(potion, nullptr, 1, nullptr);
                    std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                        "Added Potion of Milk Maid's Release");
                }
            }
        }
        if (ImGuiMCP::Button("Cure player")) {
            if (debugPlayer && OME::Management::CureMilkMaid(debugPlayer)) {
                std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                    "Player cured");
            } else {
                std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                    "Player is not a Milk Maid");
            }
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button("Cure last activated NPC")) {
            auto* npc = OME::Factions::LastActivatedActor();
            if (npc && OME::Management::CureMilkMaid(npc)) {
                std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                    "NPC cured");
            } else {
                std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                    "No activated Milk Maid to cure");
            }
        }
        if (g_debugStatus[0] != '\0') {
            ImGuiMCP::TextWrapped("%s", g_debugStatus);
        }

        ImGuiMCP::SeparatorText("Trait debug");
        if (ImGuiMCP::Button("Grant expansion trait (player)")) {
            std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                "%s", grantExpansionTrait(debugPlayer).c_str());
        }
        ImGuiMCP::SameLine();
        if (ImGuiMCP::Button("Grant expansion trait (last NPC)")) {
            auto* npc = OME::Factions::LastActivatedActor();
            std::snprintf(g_debugStatus, sizeof(g_debugStatus),
                "%s", grantExpansionTrait(npc).c_str());
        }
        ImGuiMCP::TextWrapped(
            "Debug only: grants the next missing 64-bit trait in catalog order. "
            "Normal acquisition is the 1-3 conversion roll plus maxing a "
            "bloodline capstone.");
        ImGuiMCP::TextWrapped(
            "The snapshot includes storage paths, guards, integrations, player "
            "state, withdrawal, market, managed maids and tick profiling. It is "
            "written under the user OMilkEconomy/debug folder, never the package.");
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
        g_pageMarket = OME::Locale::Get("menu.market");
        if (g_pageMarket.empty() || g_pageMarket == "menu.market") {
            g_pageMarket = "Market";
        }
        g_pageManagement = OME::Locale::Get("menu.management");
        g_pageBloodline = OME::Locale::Get("menu.bloodline");
        g_pageTraits = OME::Locale::Get("menu.traits");
        if (g_pageTraits.empty() || g_pageTraits == "menu.traits") {
            g_pageTraits = "Traits";
        }
        g_pageIntegrations = OME::Locale::Get("menu.integrations");
        g_pageLanguage = OME::Locale::Get("menu.language");
        g_pageDebug = OME::Locale::Get("menu.debug");

        SetSection("OMilkEconomy");
        AddSectionItem(g_pageGeneral, renderGeneral);
        AddSectionItem(g_pageProduction, renderProduction);
        AddSectionItem(g_pageEconomy, renderEconomy);
        AddSectionItem(g_pageMarket, renderMarket);
        if (OME::Features::SecondaryEnabled()) {
            AddSectionItem(g_pageManagement, renderManagement);
            AddSectionItem(g_pageBloodline, renderBloodline);
        }
        AddSectionItem(g_pageTraits, renderTraits);
        AddSectionItem(g_pageIntegrations, renderIntegrations);
        AddSectionItem(g_pageLanguage, renderLanguage);
        AddSectionItem(g_pageDebug, renderDebug);

        g_registered = true;
        SKSE::log::info("OME: settings menu registered in SKSE Menu Framework (v{:.1f})", version);
    }
}


