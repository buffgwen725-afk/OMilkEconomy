// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Notifications.h"

#include "OME/Locale.h"

#include <RE/M/Misc.h>
#include <RE/S/SendHUDMessage.h>
#include <SKSE/Logger.h>

#include <atomic>
#include <format>
#include <mutex>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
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

namespace OME::Notifications
{
    namespace
    {
        struct Entry
        {
            Level       level;
            std::string text;
        };

        std::mutex                        mutex_;
        std::vector<Entry>                pending_;
        std::unordered_set<std::string>   seen_;
        std::atomic<bool>                 deferLogged_{ false };

        // Mirrored from RE::MenuOpenCloseEvent by the Lifecycle menu sink, so
        // Flush() never reads RE::UI (or takes any lock) from inside a task
        // drain. Main thread only, but atomic for a consistent read.
        std::atomic<bool>                 hudVisible_{ false };
    }

    bool Register()
    {
        // Registration is centralized in Lifecycle.cpp. Notifications no longer
        // flush on kDataLoaded: the HUD movie does not exist at the main menu,
        // and calling ShowHUDMessage there wedged the following menu
        // transition (stuck Fader Menu, frozen main loop, 2026-11-30 17:34).
        // Flush() is now retried by the tick driver once the HUD is open.
        return true;
    }

    void Queue(Level a_level, std::string a_text, bool a_deduplicate)
    {
        if (a_text.empty()) {
            return;
        }

        std::lock_guard lock(mutex_);
        if (a_deduplicate && !seen_.insert(a_text).second) {
            return;
        }
        pending_.push_back({ a_level, std::move(a_text) });
    }

    void QueueLocalized(Level a_level, std::string_view a_key,
        std::string_view a_argument, bool a_deduplicate)
    {
        Queue(a_level, a_argument.empty() ?
                           localized(a_key) :
                           localized(a_key, a_argument),
            a_deduplicate);
    }

    void SetHudVisible(bool a_visible)
    {
        hudVisible_.store(a_visible, std::memory_order_release);
    }

    void Flush()
    {
        std::vector<Entry> batch;
        {
            std::lock_guard lock(mutex_);
            batch.swap(pending_);
        }

        // Mod messages only appear with a session in progress (character
        // created / save loaded), per design: the HUD movie only exists in
        // gameplay. While it is not up, put the batch back and let the tick
        // driver retry. No engine UI call is ever made from here.
        if (!hudVisible_.load(std::memory_order_acquire)) {
            if (!batch.empty()) {
                std::lock_guard lock(mutex_);
                pending_.insert(pending_.begin(), batch.begin(), batch.end());
                if (!deferLogged_.exchange(true)) {
                    SKSE::log::info(
                        "OME: HUD not ready; {} notification(s) deferred to gameplay",
                        batch.size());
                }
            }
            return;
        }
        deferLogged_.store(false);

        for (const auto& entry : batch) {
            switch (entry.level) {
            case Level::Info:
            case Level::Warning:
                RE::SendHUDMessage::ShowHUDMessage(entry.text.c_str(), nullptr, false);
                SKSE::log::info("OME HUD: {}", entry.text);
                break;
            case Level::Error:
                RE::DebugMessageBox(entry.text.c_str());
                SKSE::log::error("OME MessageBox: {}", entry.text);
                break;
            }
        }
    }

    std::size_t PendingCount()
    {
        std::lock_guard lock(mutex_);
        return pending_.size();
    }
}
