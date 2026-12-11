// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Guards.h"

#include "OME/Config.h"
#include "OME/Integrations.h"
#include "OME/OMania.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"
#include "OME/Pregnancy.h"

#include <RE/T/TESDataHandler.h>
#include <SKSE/API.h>
#include <SKSE/Logger.h>

#include <Windows.h>

#include <charconv>
#include <format>
#include <string>
#include <string_view>

namespace
{
    // SKSE 2.0.0. GetSKSEVersion() uses SKSE's packed version layout.
    constexpr std::uint32_t kMinimumSKSEVersion{ 0x02000000 };
    constexpr std::uint32_t kDefaultOStimVersion{ 0x07020000 };

    [[nodiscard]] std::uint32_t parseHexVersion(std::string_view a_text, std::uint32_t a_fallback) noexcept
    {
        if (a_text.starts_with("0x") || a_text.starts_with("0X")) {
            a_text.remove_prefix(2);
        }
        if (a_text.empty()) {
            return a_fallback;
        }

        std::uint32_t value{ 0 };
        const auto*  end = a_text.data() + a_text.size();
        const auto   result = std::from_chars(a_text.data(), end, value, 16);
        if (result.ec != std::errc{} || result.ptr != end) {
            return a_fallback;
        }
        return value;
    }

    [[nodiscard]] std::string hexVersion(std::uint32_t a_version)
    {
        return std::format("0x{:08X}", a_version);
    }

    void queueCritical(std::string a_detail)
    {
        OME::Notifications::QueueLocalized(
            OME::Notifications::Level::Error,
            "ui.messagebox.critical",
            a_detail);
    }

    template <class... Args>
    [[nodiscard]] std::string localized(std::string_view a_key, Args&&... a_args)
    {
        const auto text = OME::Locale::Get(a_key);
        try {
            return std::vformat(text, std::make_format_args(a_args...));
        } catch (const std::format_error&) {
            return text;
        }
    }
}

namespace OME::Guards
{
    namespace
    {
        Status        status_{ Status::Pending };
        std::uint32_t skseVersion_{ 0 };
        std::uint32_t ostimVersion_{ 0 };
        bool          skseOK_{ false };
        bool          ostimOK_{ false };
        bool          oarOK_{ false };
        bool          espOK_{ false };
        bool          settingsOK_{ true };
    }

    void RunAtLoad()
    {
        skseVersion_ = SKSE::GetSKSEVersion();
        skseOK_ = skseVersion_ >= kMinimumSKSEVersion && SKSE::GetMessagingInterface() != nullptr;
        if (!skseOK_) {
            const auto minimum = hexVersion(kMinimumSKSEVersion);
            const auto found = hexVersion(skseVersion_);
            const auto detail = localized("guard.skse.fail", minimum, found);
            SKSE::log::error("OME: {}", detail);
            queueCritical(detail);
        }

        const auto* ostim = SKSE::GetPluginInfo("OStim");
        ostimVersion_ = ostim ? ostim->version : 0;

        const auto minimumOStim = parseHexVersion(
            Config::Get().integrations.ostimMinVersion,
            kDefaultOStimVersion);

        // OStim may load after OME depending on SKSE load order; defer hard failure to kDataLoaded.
        if (ostim && ostimVersion_ < minimumOStim) {
            const auto minimum = hexVersion(minimumOStim);
            const auto found = hexVersion(ostimVersion_);
            const auto detail = localized("guard.ostim.old", minimum, found);
            SKSE::log::error("OME: {}", detail);
            queueCritical(detail);
        } else if (!ostim) {
            SKSE::log::info("OME: OStim not visible at load; will recheck at kDataLoaded");
        }
        ostimOK_ = ostim != nullptr && ostimVersion_ >= minimumOStim;

        settingsOK_ = !Config::UsingDefaults();
        if (!settingsOK_) {
            SKSE::log::warn("OME: {}", localized("guard.settings.defaults"));
            Notifications::QueueLocalized(Notifications::Level::Warning, "guard.settings.defaults");
        }

        if (!skseOK_) {
            status_ = Status::Blocked;
            SKSE::log::error("OME: {}", localized("guard.blocked"));
        } else if (!ostimOK_ || !settingsOK_) {
            // OStim may load after us; settings can be user-provided in Data. Recheck at kDataLoaded.
            status_ = Status::Degraded;
            if (!ostimOK_) {
                SKSE::log::warn("OME: OStim not confirmed at load; deferring final guard to kDataLoaded");
            }
            if (!settingsOK_) {
                SKSE::log::warn("OME: {}", localized("guard.degraded"));
            }
        } else {
            status_ = Status::Ready;
            SKSE::log::info("OME: {}", localized("guard.ready"));
        }

        SKSE::log::info("OME: guards at load: SKSE={} ({}), OStim={} ({}), settings={}",
            skseOK_, hexVersion(skseVersion_), ostimOK_, hexVersion(ostimVersion_), settingsOK_);
    }

    void messageHandler(SKSE::MessagingInterface::Message* a_message)
    {
        if (a_message && a_message->type == SKSE::MessagingInterface::kDataLoaded) {
            RunAtDataLoaded();
        }
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_message)
    {
        messageHandler(a_message);
    }

    bool Register()
    {
        // Registration is centralized in Lifecycle.cpp: SKSE keeps only one
        // listener per plugin per sender, so per-module registrations were
        // silently ignored for every module after the first.
        return true;
    }

    void RunAtDataLoaded()
    {
        auto* handler = RE::TESDataHandler::GetSingleton();
        espOK_ = handler &&
            (handler->LookupLoadedModByName("OMilkEconomy.esp") != nullptr ||
             handler->LookupLoadedLightModByName("OMilkEconomy.esp") != nullptr);

        // Recheck OStim at data loaded: SKSE plugin load order can make GetPluginInfo("OStim") null at load.
        if (!ostimOK_) {
            const auto* ostim = SKSE::GetPluginInfo("OStim");
            ostimVersion_ = ostim ? ostim->version : 0;
            const auto minimumOStim = parseHexVersion(Config::Get().integrations.ostimMinVersion, kDefaultOStimVersion);
            ostimOK_ = ostim != nullptr && ostimVersion_ >= minimumOStim;
            if (!ostim) {
                const auto detail = localized("guard.ostim.missing");
                SKSE::log::error("OME: {}", detail);
                queueCritical(detail);
            } else if (!ostimOK_) {
                const auto detail = localized("guard.ostim.old", hexVersion(minimumOStim), hexVersion(ostimVersion_));
                SKSE::log::error("OME: {}", detail);
                queueCritical(detail);
            } else {
                SKSE::log::info("OME: OStim detected at kDataLoaded ({})", hexVersion(ostimVersion_));
            }
        }

        // OStim and Open Animation Replacer are hard requirements. OAR is a
        // plain SKSE plugin with no queryable info API here, so probe the
        // loaded module directly: this is MO2/VFS-proof (the DLL is in this
        // process once SKSE has loaded it, wherever the file lives).
        oarOK_ = GetModuleHandleW(L"OpenAnimationReplacer.dll") != nullptr;
        if (!oarOK_) {
            const auto detail = localized("guard.oar.missing");
            SKSE::log::error("OME: {}", detail);
            queueCritical(detail);
        } else {
            SKSE::log::info("OME: Open Animation Replacer detected at kDataLoaded");
        }

        if (!espOK_) {
            status_ = Status::Blocked;
            const auto detail = localized("guard.esp.missing");
            SKSE::log::error("OME: {}", detail);
            queueCritical(detail);
            SKSE::log::error("OME: {}", localized("guard.blocked"));
        } else if (!skseOK_ || !ostimOK_ || !oarOK_) {
            status_ = Status::Blocked;
            SKSE::log::error("OME: {}", localized("guard.blocked"));
        }

        Integrations::Detect();
        Integrations::Reconcile();
        Pregnancy::Detect();  // read-only FMR faction lookup, main thread
        OME::OMania::Detect();  // read-only OMania VM probe, main thread

        if (status_ != Status::Blocked) {
            if (!settingsOK_ || Integrations::HasDegradation()) {
                status_ = Status::Degraded;
                // Degradations are mod-detection consequences: debug log and
                // the menu's Integrations page only, never the HUD.
                if (settingsOK_ && Config::Get().general.debugEnabled) {
                    SKSE::log::warn("OME: {}", localized("guard.degraded"));
                }
            } else {
                status_ = Status::Ready;
                SKSE::log::info("OME: {}", localized("guard.ready"));
            }
        }

        if (status_ == Status::Blocked) {
            SKSE::log::error("OME: core inactive, no gameplay hooks installed");
        } else {
            SKSE::log::info("OME: core active, still no gameplay hooks installed");
        }
    }

    Status GetStatus() noexcept
    {
        return status_;
    }

    bool IsOperational() noexcept
    {
        return status_ == Status::Ready || status_ == Status::Degraded;
    }

    std::uint32_t SKSEVersion() noexcept
    {
        return skseVersion_;
    }

    std::uint32_t OStimVersion() noexcept
    {
        return ostimVersion_;
    }
}
