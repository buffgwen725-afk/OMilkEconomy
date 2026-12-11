// SPDX-License-Identifier: GPL-3.0-or-later
// Optional HUD widgets on iWant Widgets (runtime-detected, toggleable from
// the SKSE Menu Framework settings page).
//
// iWant's Papyrus API (iWant_Widgets extends SKI_WidgetBase) is INSTANCE
// based: the script instance lives on the SkyUI widget quest and announces
// itself per session with the iWantWidgetsReset mod event (sender = quest
// form). OMilkEconomy therefore sinks that event, keeps the quest's VMHandle
// and calls the instance methods with DispatchMethodCall2. Widget handles are
// captured through stack callbacks and stored here: no own Papyrus, no task
// queue, no VM waiting. All dispatches are fire-and-forget from main-thread
// event contexts.

#include "OME/Widgets.h"

#include "OME/Config.h"
#include "OME/Engine.h"
#include "OME/Locale.h"
#include "OME/State.h"

#include <RE/A/Actor.h>
#include <RE/B/BSFixedString.h>
#include <RE/B/BSTEvent.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/F/FunctionArguments.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/V/Variable.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/API.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>

namespace
{
    constexpr RE::VMHandle kInvalidHandle = 0;
    constexpr int           kInvalidWidget = -1;

    std::atomic<bool>       g_available{ false };
    std::atomic<RE::VMHandle> g_questHandle{ kInvalidHandle };
    std::atomic<int>        g_textId{ kInvalidWidget };
    std::atomic<int>        g_fullnessId{ kInvalidWidget };
    std::atomic<int>        g_addictionId{ kInvalidWidget };
    std::atomic<int>        g_fullnessLabelId{ kInvalidWidget };
    std::atomic<int>        g_addictionLabelId{ kInvalidWidget };
    std::atomic<int>        g_iconLabelId{ kInvalidWidget };
    // Jug icon states (discrete, like iWant's thermometer library):
    // 0 = empty, 1 = quarter, 2 = half, 3 = threequarter, 4 = full.
    constexpr int           kJugStates = 5;
    constexpr const char*   kJugFiles[kJugStates] = {
        "OMilkEconomy/jug-empty.dds",
        "OMilkEconomy/jug-quarter.dds",
        "OMilkEconomy/jug-half.dds",
        "OMilkEconomy/jug-threequarter.dds",
        "OMilkEconomy/jug-full.dds"
    };
    std::atomic<int>        g_jugIds[kJugStates]{
        kInvalidWidget, kInvalidWidget, kInvalidWidget, kInvalidWidget, kInvalidWidget
    };
    bool                     g_sinkRegistered = false;
    bool                     g_visible{ false };
    // Set whenever a new widget id arrives (creation is asynchronous) or a
    // creation pass starts; TickMenu() re-applies visibility once the ids are
    // ready so a freshly recreated set can never stay invisible.
    std::atomic<bool>        g_needsApply{ false };

    // Widget style. Defaults match the built-in look; the optional Nordic UI
    // style patch (config/style-nordic.txt, installed by the FOMOD choice,
    // never auto-detected at runtime) overrides them.
    struct Style
    {
        std::string font{ "$EverywhereFont" };
        int meterLight[3]{ 235, 240, 255 };
        int meterDark[3]{ 120, 150, 210 };
        int addictLight[3]{ 255, 200, 200 };
        int addictDark[3]{ 170, 40, 40 };
        int transparency{ 100 };
        bool nordicPatch{ false };
    };
    Style g_style;

    [[nodiscard]] std::optional<std::filesystem::path> stylePatchPath()
    {
        if (const auto data = OME::Config::DataDirectory();
            data && std::filesystem::exists(*data / "style-nordic.txt")) {
            return *data / "style-nordic.txt";
        }
        if (const auto legacy = OME::Config::Directory();
            legacy && std::filesystem::exists(*legacy / "style-nordic.txt")) {
            return *legacy / "style-nordic.txt";
        }
        return std::nullopt;
    }

    bool parseColor(const std::string& a_value, int (&a_out)[3])
    {
        int r = 0;
        int g = 0;
        int b = 0;
        if (std::sscanf(a_value.c_str(), "%d , %d , %d", &r, &g, &b) == 3) {
            a_out[0] = std::clamp(r, 0, 255);
            a_out[1] = std::clamp(g, 0, 255);
            a_out[2] = std::clamp(b, 0, 255);
            return true;
        }
        return false;
    }

    void loadStylePatch()
    {
        const auto path = stylePatchPath();
        if (!path) {
            return;  // no patch installed: keep the built-in style
        }

        std::ifstream stream(*path);
        std::string   line;
        while (std::getline(stream, line)) {
            const auto comment = line.find(';');
            if (comment != std::string::npos) {
                line.resize(comment);
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const auto key = line.substr(0, eq);
            auto       value = line.substr(eq + 1);
            // trim
            value.erase(0, value.find_first_not_of(" \t"));
            value.erase(value.find_last_not_of(" \t\r\n") + 1);

            if (key == "font") {
                g_style.font = value;
            } else if (key == "meterLight") {
                parseColor(value, g_style.meterLight);
            } else if (key == "meterDark") {
                parseColor(value, g_style.meterDark);
            } else if (key == "addictLight") {
                parseColor(value, g_style.addictLight);
            } else if (key == "addictDark") {
                parseColor(value, g_style.addictDark);
            } else if (key == "transparency") {
                g_style.transparency = std::clamp(std::atoi(value.c_str()), 10, 100);
            }
        }

        g_style.nordicPatch = true;
        SKSE::log::info("OME: Nordic UI style patch active ({}); HUD widgets use the Nordic palette",
            path->string());
    }

    [[nodiscard]] bool enabled()
    {
        return OME::Config::Get().hud.iWantWidgets;
    }

    // Cluster geometry from the settings anchor (iWant grid 1280x720, widget
    // CENTERS): text on top, meters stacked below.
    [[nodiscard]] std::int32_t textX(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetX);
    }
    [[nodiscard]] std::int32_t textY(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetY);
    }
    [[nodiscard]] std::int32_t meterX(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetX + 40);
    }
    [[nodiscard]] std::int32_t meterY1(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetY + 50);
    }
    [[nodiscard]] std::int32_t meterY2(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetY + 90);
    }
    [[nodiscard]] std::int32_t meterScale(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetScalePercent);
    }
    [[nodiscard]] std::int32_t textSize(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(
            (std::max)(8, 24 * a_hud.widgetScalePercent / 100));
    }
    // Smaller captions over the bars.
    [[nodiscard]] std::int32_t labelSize(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(
            (std::max)(8, 16 * a_hud.widgetScalePercent / 100));
    }
    [[nodiscard]] std::int32_t labelY1(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetY + 50 - 22);
    }
    [[nodiscard]] std::int32_t labelY2(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetY + 90 - 22);
    }
    // Jug icon: below the text, where the meters sit in bar mode.
    [[nodiscard]] std::int32_t iconX(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetX);
    }
    [[nodiscard]] std::int32_t iconY(const OME::Settings::Hud& a_hud)
    {
        return static_cast<std::int32_t>(a_hud.widgetY + 55);
    }
    // Overlay caption INSIDE the jug (centered on the icon).
    [[nodiscard]] std::int32_t iconLabelX(const OME::Settings::Hud& a_hud)
    {
        return iconX(a_hud);
    }
    [[nodiscard]] std::int32_t iconLabelY(const OME::Settings::Hud& a_hud)
    {
        return iconY(a_hud);
    }

    // Bar caption per widgetBarLabelMode. Fullness carries its own value;
    // addiction is a 0..1 level, so units/liters fall back to percent.
    [[nodiscard]] std::string fullnessLabel(
        const OME::Settings::Hud& a_hud, double a_fullnessPercent, double a_fullnessUnits)
    {
        switch (a_hud.widgetBarLabelMode) {
        case 2:
            return std::format("{:.0f} u", a_fullnessUnits);
        case 3:
            return std::format("{:.1f} L",
                a_fullnessUnits / static_cast<double>(OME::Config::Get().production.unitsPerLiter));
        case 1:
        default:
            return std::format("{:.0f}%", a_fullnessPercent);
        }
    }
    [[nodiscard]] std::string addictionLabel(
        const OME::Settings::Hud& a_hud, double a_addictionPercent)
    {
        return std::format("{:.0f}%", a_addictionPercent);
    }

    // Captures an Int return value from an iWant call into a slot.
    class HandleCapture final : public RE::BSScript::IStackCallbackFunctor
    {
    public:
        HandleCapture(std::atomic<int>* a_slot, const char* a_label)
            : slot_(a_slot), label_(a_label) {}

        void operator()(RE::BSScript::Variable a_result) override
        {
            if (slot_) {
                const auto id = a_result.GetSInt();
                slot_->store(id);
                SKSE::log::info("OME: widget handle '{}' = {}", label_, id);
                if (id != kInvalidWidget) {
                    g_needsApply.store(true, std::memory_order_release);
                }
            }
        }

        bool CanSave() const override { return false; }
        void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

    private:
        std::atomic<int>* slot_;
        const char*       label_;
    };

    void callInstance(const char* a_function, RE::BSScript::IFunctionArguments* a_args,
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>& a_callback)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        const auto handle = g_questHandle.load(std::memory_order_acquire);
        if (!vm || handle == kInvalidHandle) {
            delete a_args;  // DispatchMethodCall2 would own it otherwise
            return;
        }
        vm->DispatchMethodCall2(handle, RE::BSFixedString("iWant_Widgets"),
            RE::BSFixedString(a_function), a_args, a_callback);
    }

    void callCapture(const char* a_function, RE::BSScript::IFunctionArguments* a_args,
        std::atomic<int>* a_slot, const char* a_label)
    {
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(
            new HandleCapture(a_slot, a_label));
        callInstance(a_function, a_args, callback);
    }

    void callVoid(const char* a_function, RE::BSScript::IFunctionArguments* a_args)
    {
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        callInstance(a_function, a_args, callback);
    }

    void createWidgets()
    {
        const auto& hud = OME::Config::Get().hud;

        // Initial text carries the current stats so the HUD is correct even
        // before the first post-creation update; created INVISIBLE:
        // UpdatePlayerStats decides relevance (Milk Maid gate) and values.
        auto* player = RE::PlayerCharacter::GetSingleton();
        double liters = 0.0;
        double fullnessPercent = 0.0;
        double addictionPercent = 0.0;
        bool   isMaid = false;
        if (player) {
            const auto state = OME::State::Find(std::format("0x{:08X}", player->GetFormID()));
            if (state) {
                isMaid = state->isMilkMaid;
                liters = state->totalProducedUnits /
                         static_cast<double>(OME::Config::Get().production.unitsPerLiter);
                const auto capacity = OME::Engine::CapacityUnits(liters);
                fullnessPercent = capacity > 0.0 ? state->fullnessUnits / capacity * 100.0 : 0.0;
                addictionPercent = state->milkAddiction * 100.0;
            }
        }
        const auto text = std::format("{}: {:.1f} L | {}: {:.0f}% | {}: {:.0f}%",
            OME::Locale::Get("fluid.0"), liters,
            OME::Locale::Get("menu.production"), fullnessPercent,
            OME::Locale::Get("menu.debug"), addictionPercent);

        g_textId.store(kInvalidWidget);
        g_fullnessId.store(kInvalidWidget);
        g_addictionId.store(kInvalidWidget);
        g_fullnessLabelId.store(kInvalidWidget);
        g_addictionLabelId.store(kInvalidWidget);
        g_iconLabelId.store(kInvalidWidget);
        for (auto& slot : g_jugIds) {
            slot.store(kInvalidWidget);
        }
        g_visible = false;

        // ALL elements are created once: text, both meters, both captions and
        // the five jug states. Style switching then only toggles visibility
        // (no recreate), which avoids the async-handle window where a freshly
        // recreated set stayed invisible because its ids arrived later.
        callCapture("loadText",
            RE::MakeFunctionArguments<RE::BSFixedString, RE::BSFixedString, std::int32_t,
                std::int32_t, std::int32_t, bool>(
                RE::BSFixedString(text), RE::BSFixedString(g_style.font),
                textSize(hud), textX(hud), textY(hud), false),
            &g_textId, "text");

        callCapture("loadMeter",
            RE::MakeFunctionArguments<std::int32_t, std::int32_t, bool>(
                meterX(hud), meterY1(hud), false),
            &g_fullnessId, "meter.fullness");

        callCapture("loadMeter",
            RE::MakeFunctionArguments<std::int32_t, std::int32_t, bool>(
                meterX(hud), meterY2(hud), false),
            &g_addictionId, "meter.addiction");

        // Captions over the bars (percent/units/liters, settings-driven).
        callCapture("loadText",
            RE::MakeFunctionArguments<RE::BSFixedString, RE::BSFixedString, std::int32_t,
                std::int32_t, std::int32_t, bool>(
                RE::BSFixedString(""), RE::BSFixedString("$EverywhereFont"),
                labelSize(hud), meterX(hud), labelY1(hud), false),
            &g_fullnessLabelId, "label.fullness");
        callCapture("loadText",
            RE::MakeFunctionArguments<RE::BSFixedString, RE::BSFixedString, std::int32_t,
                std::int32_t, std::int32_t, bool>(
                RE::BSFixedString(""), RE::BSFixedString("$EverywhereFont"),
                labelSize(hud), meterX(hud), labelY2(hud), false),
            &g_addictionLabelId, "label.addiction");

        // Jug icon states. Discrete states like iWant's thermometer library;
        // paths are relative to Data\Interface\exported.
        for (int i = 0; i < kJugStates; ++i) {
            callCapture("loadWidget",
                RE::MakeFunctionArguments<RE::BSFixedString, std::int32_t,
                    std::int32_t, bool>(
                    RE::BSFixedString(kJugFiles[i]), iconX(hud), iconY(hud), false),
                &g_jugIds[i], kJugFiles[i]);
        }

        // Caption centered INSIDE the jug (percent/units/liters, same mode as
        // the bar captions).
        callCapture("loadText",
            RE::MakeFunctionArguments<RE::BSFixedString, RE::BSFixedString, std::int32_t,
                std::int32_t, std::int32_t, bool>(
                RE::BSFixedString(""), RE::BSFixedString("$EverywhereFont"),
                labelSize(hud), iconLabelX(hud), iconLabelY(hud), false),
            &g_iconLabelId, "icon.label");

        // Half-scale by default: zoom applies to meters (text size was baked
        // into loadText above).
        const auto scale = meterScale(hud);
        const auto fullnessId = g_fullnessId.load(std::memory_order_acquire);
        if (fullnessId != kInvalidWidget) {
            callVoid("setZoom",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(fullnessId), std::int32_t(scale), std::int32_t(scale)));
        }
        const auto addictionId = g_addictionId.load(std::memory_order_acquire);
        if (addictionId != kInvalidWidget) {
            callVoid("setZoom",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(addictionId), std::int32_t(scale), std::int32_t(scale)));
        }
        for (auto& slot : g_jugIds) {
            const auto id = slot.load(std::memory_order_acquire);
            if (id != kInvalidWidget) {
                callVoid("setZoom",
                    RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                        std::int32_t(id), std::int32_t(scale), std::int32_t(scale)));
            }
        }

        // Fullness meter: light -> dark. Addiction meter: light -> dark.
        // Colors come from the style (built-in or the Nordic UI patch).
        callVoid("setMeterRGB",
            RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t,
                std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                std::int32_t, std::int32_t, std::int32_t>(
                std::int32_t(g_fullnessId.load(std::memory_order_acquire)),
                std::int32_t(g_style.meterLight[0]), std::int32_t(g_style.meterLight[1]),
                std::int32_t(g_style.meterLight[2]),
                std::int32_t(g_style.meterDark[0]), std::int32_t(g_style.meterDark[1]),
                std::int32_t(g_style.meterDark[2]),
                std::int32_t(127), std::int32_t(127), std::int32_t(127)));
        callVoid("setMeterRGB",
            RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t,
                std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                std::int32_t, std::int32_t, std::int32_t>(
                std::int32_t(g_addictionId.load(std::memory_order_acquire)),
                std::int32_t(g_style.addictLight[0]), std::int32_t(g_style.addictLight[1]),
                std::int32_t(g_style.addictLight[2]),
                std::int32_t(g_style.addictDark[0]), std::int32_t(g_style.addictDark[1]),
                std::int32_t(g_style.addictDark[2]),
                std::int32_t(127), std::int32_t(127), std::int32_t(127)));

        // Optional transparency from the style patch.
        if (g_style.transparency < 100) {
            for (auto* slot : { &g_textId, &g_fullnessId, &g_addictionId,
                    &g_fullnessLabelId, &g_addictionLabelId, &g_iconLabelId }) {
                const auto id = slot->load(std::memory_order_acquire);
                if (id != kInvalidWidget) {
                    callVoid("setTransparency",
                        RE::MakeFunctionArguments<std::int32_t, std::int32_t>(
                            std::int32_t(id), std::int32_t(g_style.transparency)));
                }
            }
            for (auto& slot : g_jugIds) {
                const auto id = slot.load(std::memory_order_acquire);
                if (id != kInvalidWidget) {
                    callVoid("setTransparency",
                        RE::MakeFunctionArguments<std::int32_t, std::int32_t>(
                            std::int32_t(id), std::int32_t(g_style.transparency)));
                }
            }
        }

        SKSE::log::info("OME: HUD widgets created (iWant Widgets, style {}, scale {}%, at {}/{})",
            hud.widgetStyleMode, hud.widgetScalePercent, hud.widgetX, hud.widgetY);

        // Decide visibility + first values right away.
        OME::Widgets::UpdatePlayerStats();
    }

    void destroyWidgets()
    {
        for (auto* slot : { &g_textId, &g_fullnessId, &g_addictionId,
                &g_fullnessLabelId, &g_addictionLabelId, &g_iconLabelId }) {
            const auto id = slot->load(std::memory_order_acquire);
            if (id != kInvalidWidget) {
                callVoid("destroy", RE::MakeFunctionArguments<std::int32_t>(std::int32_t(id)));
            }
            slot->store(kInvalidWidget);
        }
        for (auto& slot : g_jugIds) {
            const auto id = slot.load(std::memory_order_acquire);
            if (id != kInvalidWidget) {
                callVoid("destroy", RE::MakeFunctionArguments<std::int32_t>(std::int32_t(id)));
            }
            slot.store(kInvalidWidget);
        }
        g_visible = false;
        SKSE::log::info("OME: HUD widgets destroyed");
    }

    class ModCallbackSink final : public RE::BSTEventSink<SKSE::ModCallbackEvent>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(
            const SKSE::ModCallbackEvent* a_event,
            RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
        {
            if (!a_event || a_event->eventName != "iWantWidgetsReset" || !a_event->sender) {
                return RE::BSEventNotifyControl::kContinue;
            }

            // iWant's SkyUI widget quest announces every session reset with
            // itself as the sender: keep its VM handle for instance calls.
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm) {
                return RE::BSEventNotifyControl::kContinue;
            }
            g_questHandle.store(
                vm->GetObjectHandlePolicy1()->GetHandleForObject(
                    a_event->sender->GetFormType(), a_event->sender),
                std::memory_order_release);

            if (enabled()) {
                // iWant's reset contract: old handles are meant to be
                // discarded. Destroy our previous set first so resets cannot
                // accumulate duplicate overlapping widgets (ids 1..42 in the
                // 22:56 session).
                destroyWidgets();
                createWidgets();
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    ModCallbackSink g_sink;
}

namespace OME::Widgets
{
    bool Register()
    {
        // Installer-time style patch (never auto-detected): presence of
        // style-nordic.txt activates the Nordic UI look for the widgets.
        loadStylePatch();

        // iWant ships an .esl (light plugin): LookupLoadedModByName only sees
        // regular plugins, so probe the light list too.
        auto* handler = RE::TESDataHandler::GetSingleton();
        g_available.store(
            handler &&
                (handler->LookupLoadedModByName("iWant Widgets.esl") != nullptr ||
                 handler->LookupLoadedLightModByName("iWant Widgets.esl") != nullptr),
            std::memory_order_release);

        if (!g_available.load(std::memory_order_acquire)) {
            SKSE::log::info(
                "OME: iWant Widgets.esl not loaded; HUD widgets unavailable (mod keeps working)");
            return true;
        }

        if (!g_sinkRegistered) {
            auto* source = SKSE::GetModCallbackEventSource();
            if (source) {
                source->AddEventSink(&g_sink);
                g_sinkRegistered = true;
                SKSE::log::info("OME: iWant Widgets sink registered (HUD widgets available)");
            } else {
                SKSE::log::warn("OME: mod callback source unavailable; widgets not registered");
            }
        }
        return true;
    }

    bool IsAvailable() noexcept
    {
        return g_available.load(std::memory_order_acquire);
    }

    bool IsNordicStyleActive() noexcept
    {
        return g_style.nordicPatch;
    }

    void SetEnabled(bool a_enabled)
    {
        if (!g_available.load(std::memory_order_acquire)) {
            return;
        }
        if (a_enabled) {
            // Creates only when the iWant handle is already known (mid-session
            // toggles); otherwise the next iWantWidgetsReset creates them.
            if (g_questHandle.load(std::memory_order_acquire) != kInvalidHandle) {
                createWidgets();
            }
        } else {
            destroyWidgets();
        }
    }

    void applyVisibility(std::atomic<int>& a_slot, bool a_visible)
    {
        const auto id = a_slot.load(std::memory_order_acquire);
        if (id == kInvalidWidget) {
            return;
        }
        callVoid("setVisible",
            RE::MakeFunctionArguments<std::int32_t, std::int32_t>(
                std::int32_t(id), std::int32_t(a_visible ? 1 : 0)));
    }

    void UpdatePlayerStats()
    {
        // This pass IS the apply; any pending flag is satisfied by it.
        g_needsApply.store(false, std::memory_order_release);

        if (!enabled() || !g_available.load(std::memory_order_acquire)) {
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }

        double liters = 0.0;
        double fullnessPercent = 0.0;
        double addictionPercent = 0.0;
        bool   isMaid = false;
        const auto state = OME::State::Find(std::format("0x{:08X}", player->GetFormID()));
        if (state) {
            isMaid = state->isMilkMaid;
            liters = state->totalProducedUnits /
                     static_cast<double>(OME::Config::Get().production.unitsPerLiter);
            const auto capacity = OME::Engine::CapacityUnits(liters);
            fullnessPercent = capacity > 0.0 ? state->fullnessUnits / capacity * 100.0 : 0.0;
            addictionPercent = state->milkAddiction * 100.0;
        }

        // Relevance (auto-show/hide), by mode:
        //   0 always, 1 Milk Maid, 2 fullness >= widgetRelevancePercent,
        //   3 sellable (fullness >= economy npcSaleThresholdPercent).
        const auto& hud = OME::Config::Get().hud;
        bool show = true;
        switch (hud.widgetRelevanceMode) {
        case 1:
            show = isMaid;
            break;
        case 2:
            show = fullnessPercent >= static_cast<double>(hud.widgetRelevancePercent);
            break;
        case 3:
            show = fullnessPercent >=
                static_cast<double>(OME::Config::Get().economy.npcSaleThresholdPercent);
            break;
        case 0:
        default:
            show = true;
            break;
        }
        if (show != g_visible) {
            SKSE::log::info("OME: HUD widgets {} (maid={}, style={})",
                show ? "shown" : "hidden", isMaid, hud.widgetStyleMode);
        }
        g_visible = show;

        // Deterministic per-slot visibility: bars and jug are alternatives of
        // the SAME live widget set, so a style switch is just this pass (no
        // recreate, no async-handle window).
        const bool bars = show && hud.widgetStyleMode != 1;
        const bool icon = show && hud.widgetStyleMode != 0;
        const bool captions = bars && hud.widgetBarLabelMode != 0;
        int jugState = 0;
        if (fullnessPercent >= 100.0) {
            jugState = 4;
        } else if (fullnessPercent >= 75.0) {
            jugState = 3;
        } else if (fullnessPercent >= 50.0) {
            jugState = 2;
        } else if (fullnessPercent >= 25.0) {
            jugState = 1;
        }

        applyVisibility(g_textId, show);
        applyVisibility(g_fullnessId, bars);
        applyVisibility(g_addictionId, bars);
        applyVisibility(g_fullnessLabelId, captions);
        applyVisibility(g_addictionLabelId, captions);
        applyVisibility(g_iconLabelId, icon && hud.widgetBarLabelMode != 0);
        for (int i = 0; i < kJugStates; ++i) {
            applyVisibility(g_jugIds[i], icon && i == jugState);
        }

        if (!show) {
            return;
        }

        const auto textId = g_textId.load(std::memory_order_acquire);
        if (textId != kInvalidWidget) {
            const auto text = std::format("{}: {:.1f} L | {}: {:.0f}% | {}: {:.0f}%",
                OME::Locale::Get("fluid.0"), liters,
                OME::Locale::Get("menu.production"), fullnessPercent,
                OME::Locale::Get("menu.debug"), addictionPercent);
            callVoid("setText",
                RE::MakeFunctionArguments<std::int32_t, RE::BSFixedString>(
                    std::int32_t(textId), RE::BSFixedString(text)));
        }

        const auto fullnessId = g_fullnessId.load(std::memory_order_acquire);
        if (fullnessId != kInvalidWidget) {
            const auto percent = static_cast<std::int32_t>(
                fullnessPercent < 0.0 ? 0.0 : (fullnessPercent > 100.0 ? 100.0 : fullnessPercent));
            callVoid("setMeterPercent",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t>(
                    std::int32_t(fullnessId), std::int32_t(percent)));
        }

        const auto addictionId = g_addictionId.load(std::memory_order_acquire);
        if (addictionId != kInvalidWidget) {
            const auto percent = static_cast<std::int32_t>(
                addictionPercent < 0.0 ? 0.0 : (addictionPercent > 100.0 ? 100.0 : addictionPercent));
            callVoid("setMeterPercent",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t>(
                    std::int32_t(addictionId), std::int32_t(percent)));
        }

        // Captions over the bars (fullness follows the label mode; addiction
        // is a 0..1 level so it always reads as percent).
        const auto fullnessLabelId = g_fullnessLabelId.load(std::memory_order_acquire);
        if (fullnessLabelId != kInvalidWidget) {
            const auto label = hud.widgetBarLabelMode == 0 ?
                                   std::string{} :
                                   fullnessLabel(hud, fullnessPercent,
                                       state ? state->fullnessUnits : 0.0);
            callVoid("setText",
                RE::MakeFunctionArguments<std::int32_t, RE::BSFixedString>(
                    std::int32_t(fullnessLabelId), RE::BSFixedString(label)));
        }
        const auto addictionLabelId = g_addictionLabelId.load(std::memory_order_acquire);
        if (addictionLabelId != kInvalidWidget) {
            const auto label = hud.widgetBarLabelMode == 0 ?
                                   std::string{} :
                                   addictionLabel(hud, addictionPercent);
            callVoid("setText",
                RE::MakeFunctionArguments<std::int32_t, RE::BSFixedString>(
                    std::int32_t(addictionLabelId), RE::BSFixedString(label)));
        }

        // Caption centered inside the jug: same fullness value as the bar
        // caption (percent/units/liters chosen with the overlay mode).
        const auto iconLabelId = g_iconLabelId.load(std::memory_order_acquire);
        if (iconLabelId != kInvalidWidget) {
            const auto label = hud.widgetBarLabelMode == 0 ?
                                   std::string{} :
                                   fullnessLabel(hud, fullnessPercent,
                                       state ? state->fullnessUnits : 0.0);
            callVoid("setText",
                RE::MakeFunctionArguments<std::int32_t, RE::BSFixedString>(
                    std::int32_t(iconLabelId), RE::BSFixedString(label)));
            // Dark-gray base color for contrast over the white jug
            // (iWant loadText creates the field white). Idempotent.
            callVoid("setRGB",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t,
                    std::int32_t, std::int32_t>(
                    std::int32_t(iconLabelId), std::int32_t(60), std::int32_t(60),
                    std::int32_t(60)));
        }

        // Re-apply geometry every pass: iWant centers image widgets before
        // the DDS finishes loading, so a fresh session shows them offset until
        // a later setPos/setZoom triggers _updateCenter again (this is what a
        // manual slider nudge did). Idempotent, main-thread event contexts.
        ApplyPlacement();
        ApplyScale();
    }

    void ApplyPlacement()
    {
        if (!enabled() || !g_available.load(std::memory_order_acquire)) {
            return;
        }
        const auto& hud = OME::Config::Get().hud;

        const auto textId = g_textId.load(std::memory_order_acquire);
        if (textId != kInvalidWidget) {
            callVoid("setPos",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(textId), textX(hud), textY(hud)));
        }
        const auto fullnessId = g_fullnessId.load(std::memory_order_acquire);
        if (fullnessId != kInvalidWidget) {
            callVoid("setPos",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(fullnessId), meterX(hud), meterY1(hud)));
        }
        const auto addictionId = g_addictionId.load(std::memory_order_acquire);
        if (addictionId != kInvalidWidget) {
            callVoid("setPos",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(addictionId), meterX(hud), meterY2(hud)));
        }
        const auto fullnessLabelId = g_fullnessLabelId.load(std::memory_order_acquire);
        if (fullnessLabelId != kInvalidWidget) {
            callVoid("setPos",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(fullnessLabelId), meterX(hud), labelY1(hud)));
        }
        const auto addictionLabelId = g_addictionLabelId.load(std::memory_order_acquire);
        if (addictionLabelId != kInvalidWidget) {
            callVoid("setPos",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(addictionLabelId), meterX(hud), labelY2(hud)));
        }
        for (auto& slot : g_jugIds) {
            const auto id = slot.load(std::memory_order_acquire);
            if (id != kInvalidWidget) {
                callVoid("setPos",
                    RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                        std::int32_t(id), iconX(hud), iconY(hud)));
            }
        }
        const auto iconLabelId = g_iconLabelId.load(std::memory_order_acquire);
        if (iconLabelId != kInvalidWidget) {
            callVoid("setPos",
                RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                    std::int32_t(iconLabelId), iconLabelX(hud), iconLabelY(hud)));
        }
    }

    void ApplyScale()
    {
        if (!enabled() || !g_available.load(std::memory_order_acquire)) {
            return;
        }
        const auto scale = meterScale(OME::Config::Get().hud);

        for (auto* slot : { &g_fullnessId, &g_addictionId }) {
            const auto id = slot->load(std::memory_order_acquire);
            if (id != kInvalidWidget) {
                callVoid("setZoom",
                    RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                        std::int32_t(id), std::int32_t(scale), std::int32_t(scale)));
            }
        }
        for (auto& slot : g_jugIds) {
            const auto id = slot.load(std::memory_order_acquire);
            if (id != kInvalidWidget) {
                callVoid("setZoom",
                    RE::MakeFunctionArguments<std::int32_t, std::int32_t, std::int32_t>(
                        std::int32_t(id), std::int32_t(scale), std::int32_t(scale)));
            }
        }
    }

    void TickMenu()
    {
        // Settings-menu render thread, once per frame while the menu is open.
        // Re-applies visibility AND scale once asynchronously-created widget
        // ids land (createWidgets' dispatches fire before the ids exist).
        if (g_needsApply.load(std::memory_order_acquire)) {
            UpdatePlayerStats();
            ApplyScale();
        }
    }
}

