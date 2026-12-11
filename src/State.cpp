// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/State.h"

#include "OME/Config.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"

#include <RE/C/Calendar.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <utility>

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

    std::string sanitize(std::string a_name)
    {
        for (char& c : a_name) {
            const auto uc = static_cast<unsigned char>(c);
            if (!std::isalnum(uc) && c != '_' && c != '-') {
                c = '_';
            }
        }
        return a_name.empty() ? "current" : a_name;
    }

    std::string saveNameFromMessage(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message || !a_message->data || a_message->dataLen == 0) {
            return {};
        }
        const auto* text = static_cast<const char*>(a_message->data);
        const auto raw = std::string(text, std::min<std::size_t>(a_message->dataLen, 4096));
        return sanitize(std::filesystem::path(raw.c_str()).stem().string());
    }

    // Some mods dispatch the same SKSE message IDs with unrelated payloads.
    // Only treat a payload as a save path when it actually looks like one.
    [[nodiscard]] bool hasSavePath(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message || !a_message->data || a_message->dataLen < 5) {
            return false;
        }
        const auto* text = static_cast<const char*>(a_message->data);
        const auto raw = std::string(text, std::min<std::size_t>(a_message->dataLen, 4096));
        return raw.find(".ess") != std::string::npos ||
               raw.find('\\') != std::string::npos ||
               raw.find('/') != std::string::npos;
    }

    [[nodiscard]] bool isSKSEMessage(SKSE::MessagingInterface::Message* a_message)
    {
        return a_message && a_message->sender && std::string(a_message->sender) == "SKSE";
    }

    json actorToJson(const OME::State::ActorState& a_state)
    {
        return {
            { "fullnessUnits", a_state.fullnessUnits },
            { "totalProducedUnits", a_state.totalProducedUnits },
            { "milkAddiction", a_state.milkAddiction },
            { "isMilkMaid", a_state.isMilkMaid },
            { "consumptionUnits", a_state.consumptionUnits },
            { "consumptionWindowStart", a_state.consumptionWindowStart },
            { "wombTattoo", a_state.wombTattoo },
            { "wombTattooAt", a_state.wombTattooAt },
            { "tattooFlags", a_state.tattooFlags },
            { "lactacidBoostUntil", a_state.lactacidBoostUntil },
            { "vendorCooldownUntil", a_state.vendorCooldownUntil }
        };
    }

    OME::State::ActorState jsonToActor(const json& a_entry)
    {
        OME::State::ActorState state;
        state.fullnessUnits = readValue(a_entry, "fullnessUnits", state.fullnessUnits);
        state.totalProducedUnits = readValue(a_entry, "totalProducedUnits", state.totalProducedUnits);
        state.milkAddiction = readValue(a_entry, "milkAddiction", state.milkAddiction);
        state.isMilkMaid = readValue(a_entry, "isMilkMaid", state.isMilkMaid);
        state.consumptionUnits = readValue(a_entry, "consumptionUnits", state.consumptionUnits);
        state.consumptionWindowStart = readValue(a_entry, "consumptionWindowStart", state.consumptionWindowStart);
        state.wombTattoo = readValue(a_entry, "wombTattoo", state.wombTattoo);
        state.wombTattooAt = readValue(a_entry, "wombTattooAt", state.wombTattooAt);
        state.tattooFlags = readValue(a_entry, "tattooFlags", state.tattooFlags);
        state.lactacidBoostUntil = readValue(a_entry, "lactacidBoostUntil", state.lactacidBoostUntil);
        state.vendorCooldownUntil = readValue(a_entry, "vendorCooldownUntil", state.vendorCooldownUntil);
        return state;
    }
}

namespace OME::State
{
    namespace
    {
        std::mutex                              mutex_;
        std::unordered_map<std::string, ActorState> actors_;
        std::string                             saveName_{ "current" };
        bool                                    dirty_{ false };
        std::uint64_t                           generation_{ 0 };
        std::atomic<bool>                       writeScheduled_{ false };
        WriteMode                               writeMode_{ WriteMode::Dirty };

        std::optional<std::filesystem::path> statePath()
        {
            const auto directory = Config::Directory();
            if (!directory) {
                return std::nullopt;
            }
            return *directory / "state" / saveName_ / "state.json";
        }

        void scheduleWrite()
        {
            if (writeScheduled_.exchange(true)) {
                return;
            }
            const auto run = []() {
                writeScheduled_ = false;
                Save(true);
            };
            if (const auto* tasks = SKSE::GetTaskInterface(); tasks) {
                tasks->AddTask(run);
            } else {
                SKSE::log::warn("OME: task interface unavailable; writing state synchronously");
                run();
            }
        }

        void messageHandler(SKSE::MessagingInterface::Message* a_message)
        {
            if (!a_message) {
                return;
            }

            const auto sender = a_message->sender ? a_message->sender : "(null)";
            const bool skse = isSKSEMessage(a_message);
            const bool path = hasSavePath(a_message);

            switch (a_message->type) {
            case SKSE::MessagingInterface::kNewGame:
                if (!skse) {
                    break;
                }
                SKSE::log::info("OME: lifecycle kNewGame sender={}", sender);
                Clear();
                SetSaveName("current");
                break;
            case SKSE::MessagingInterface::kPreLoadGame:
                if (!skse && !path) {
                    break;
                }
                SKSE::log::info("OME: lifecycle kPreLoadGame sender={}", sender);
                // Flush the OUTGOING save under its own folder before the game
                // switches. The incoming name is applied here; kPostLoadGame
                // carries a bool, not a path.
                if (path) {
                    if (const auto name = saveNameFromMessage(a_message); !name.empty()) {
                        SetSaveName(name);
                    }
                }
                Save();
                break;
            case SKSE::MessagingInterface::kPostLoadGame:
                if (!skse) {
                    break;
                }
                SKSE::log::info("OME: lifecycle kPostLoadGame sender={}", sender);
                Load();
                break;
            case SKSE::MessagingInterface::kSaveGame:
                if (!skse && !path) {
                    break;
                }
                SKSE::log::info("OME: lifecycle kSaveGame sender={}", sender);
                // The game has already written its .ess. A first save moves the
                // snapshot from "current" into the named folder; the old folder
                // is left intact (P287). Write synchronously on the main thread.
                if (path) {
                    if (const auto name = saveNameFromMessage(a_message); !name.empty()) {
                        SetSaveName(name);
                    }
                }
                Save();
                break;
            case SKSE::MessagingInterface::kDeleteGame:
                if (!skse && !path) {
                    break;
                }
                SKSE::log::info("OME: game deleted ({})", path ? saveNameFromMessage(a_message) : "current");
                break;
            default:
                break;
            }
        }
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_message)
    {
        messageHandler(a_message);
    }

    bool Register()
    {
        // Registration is centralized in Lifecycle.cpp.
        writeMode_ = Config::Get().persistence.immediateWrites ?
                         WriteMode::Immediate :
                         WriteMode::Dirty;

        SKSE::log::info("OME: state persistence ready ({} mode, folder {})",
            writeMode_ == WriteMode::Dirty ? "dirty" : "immediate",
            saveName_);
        return true;
    }

    void Load()
    {
        const auto path = statePath();
        if (!path || !std::filesystem::exists(*path)) {
            SKSE::log::info("OME: no state file at {}; using defaults", path ? path->string() : "unknown");
            Clear();
            return;
        }

        json root;
        try {
            std::ifstream stream(*path);
            stream >> root;
        } catch (const json::exception&) {
            const auto text = Locale::Get("state.error");
            SKSE::log::warn("OME: {}", text);
            Notifications::Queue(Notifications::Level::Warning, text);
            Clear();
            return;
        }

        if (!root.is_object() || !root.value("actors", json::object()).is_object()) {
            const auto text = Locale::Get("state.error");
            SKSE::log::warn("OME: {}", text);
            Notifications::Queue(Notifications::Level::Warning, text);
            Clear();
            return;
        }

        std::unordered_map<std::string, ActorState> loaded;
        for (const auto& [key, entry] : root.value("actors", json::object()).items()) {
            loaded.emplace(key, jsonToActor(entry));
        }

        {
            std::lock_guard lock(mutex_);
            actors_ = std::move(loaded);
            dirty_ = false;
            ++generation_;
        }

        SKSE::log::info("OME: {}", Locale::Get("state.loaded"));
    }

    bool Save(bool a_force)
    {
        std::string             folderName;
        json                    payload;
        std::uint64_t           snapshotGeneration{ 0 };

        {
            std::lock_guard lock(mutex_);
            if (!dirty_ && !a_force) {
                return false;
            }
            folderName = saveName_;
            auto actors = json::object();
            for (const auto& [key, state] : actors_) {
                actors[key] = actorToJson(state);
            }
            payload = {
                { "schemaVersion", 1 },
                { "saveName", folderName },
                { "actors", std::move(actors) }
            };
            snapshotGeneration = generation_;
        }

        const auto directory = Config::Directory();
        if (!directory) {
            SKSE::log::error("OME: cannot resolve the state directory");
            return false;
        }

        const auto folder = *directory / "state" / folderName;
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        if (ec) {
            SKSE::log::error("OME: cannot create {}: {}", folder.string(), ec.message());
            return false;
        }

        const auto path = folder / "state.json";
        std::ofstream stream(path, std::ios::trunc);
        if (!stream) {
            SKSE::log::error("OME: cannot write {}", path.string());
            return false;
        }
        stream << payload.dump(2) << '\n';
        stream.flush();
        if (!stream) {
            SKSE::log::error("OME: failed while writing {}", path.string());
            return false;
        }

        {
            std::lock_guard lock(mutex_);
            if (generation_ == snapshotGeneration) {
                dirty_ = false;
            }
        }

        SKSE::log::info("OME: {} ({})", Locale::Get("state.saved"), path.string());
        return true;
    }

    ActorState& GetOrCreate(const std::string& a_actorKey)
    {
        std::lock_guard lock(mutex_);
        return actors_[a_actorKey];
    }

    void Mutate(const std::string& a_actorKey, std::function<void(ActorState&)> a_fn)
    {
        {
            std::lock_guard lock(mutex_);
            auto& state = actors_[a_actorKey];
            if (a_fn) {
                a_fn(state);
            }
            dirty_ = true;
            ++generation_;
        }
        if (writeMode_ == WriteMode::Immediate) {
            scheduleWrite();
        }
    }

    std::optional<ActorState> Find(const std::string& a_actorKey)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorKey);
        if (it == actors_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    void MarkDirty()
    {
        {
            std::lock_guard lock(mutex_);
            dirty_ = true;
            ++generation_;
        }
        if (writeMode_ == WriteMode::Immediate) {
            scheduleWrite();
        }
    }

    void SetSaveName(std::string a_name)
    {
        std::lock_guard lock(mutex_);
        saveName_ = sanitize(std::move(a_name));
    }

    std::string SaveName()
    {
        std::lock_guard lock(mutex_);
        return saveName_;
    }

    bool IsDirty()
    {
        std::lock_guard lock(mutex_);
        return dirty_;
    }

    bool HasState(const std::string& a_actorKey)
    {
        std::lock_guard lock(mutex_);
        return actors_.find(a_actorKey) != actors_.end();
    }

    std::size_t ActorCount()
    {
        std::lock_guard lock(mutex_);
        return actors_.size();
    }

    std::vector<std::string> Keys()
    {
        std::lock_guard lock(mutex_);
        std::vector<std::string> keys;
        keys.reserve(actors_.size());
        for (const auto& [key, state] : actors_) {
            keys.push_back(key);
        }
        return keys;
    }

    void Clear()
    {
        std::lock_guard lock(mutex_);
        actors_.clear();
        dirty_ = false;
        ++generation_;
    }

    WriteMode GetWriteMode() noexcept
    {
        return writeMode_;
    }

    double CurrentGameTime()
    {
        if (const auto* calendar = RE::Calendar::GetSingleton(); calendar) {
            return static_cast<double>(calendar->GetHoursPassed());
        }
        return 0.0;
    }
}
