// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Fhu.h"

#include "OME/Config.h"
#include "OME/Integrations.h"

#include <RE/A/Actor.h>
#include <RE/B/BSFixedString.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/F/FunctionArguments.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESQuest.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace
{
    constexpr std::string_view kPlugin{ "sr_FillHerUp.esp" };
    constexpr std::uint32_t    kQuestLocalID{ 0x000D63 };
    constexpr std::string_view kScript{ "sr_inflateQuest" };

    std::atomic<bool> g_resolved{ false };
    RE::TESQuest*     g_quest{ nullptr };

    std::mutex g_mutex;
    std::unordered_map<RE::FormID, float> g_totalCum;
    std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> g_lastPoll;

    class CumCallback final : public RE::BSScript::IStackCallbackFunctor
    {
    public:
        explicit CumCallback(RE::FormID a_actorID) : actorID_(a_actorID) {}

        void operator()(RE::BSScript::Variable a_result) override
        {
            if (!a_result.IsFloat()) {
                return;
            }
            const float value = (std::max)(0.0f, a_result.GetFloat());
            std::lock_guard lock(g_mutex);
            g_totalCum[actorID_] = value;
        }

        void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

    private:
        RE::FormID actorID_;
    };

    bool Resolve()
    {
        if (g_resolved.load(std::memory_order_acquire)) {
            return g_quest != nullptr;
        }
        g_resolved.store(true, std::memory_order_release);
        if (!OME::Integrations::IsActive(OME::Integrations::ID::FHU)) {
            return false;
        }
        if (auto* data = RE::TESDataHandler::GetSingleton()) {
            g_quest = data->LookupForm<RE::TESQuest>(kQuestLocalID, kPlugin);
        }
        if (g_quest) {
            SKSE::log::info("OME FHU: retention quest resolved ({:08X})", g_quest->GetFormID());
        } else {
            SKSE::log::info("OME FHU: sr_inflateQuest not found; retention boost disabled");
        }
        return g_quest != nullptr;
    }
}

namespace OME::Fhu
{
    void OnGameLoaded()
    {
        g_quest = nullptr;
        g_resolved.store(false, std::memory_order_release);
        {
            std::lock_guard lock(g_mutex);
            g_totalCum.clear();
            g_lastPoll.clear();
        }
        (void)Resolve();
        SKSE::log::info("OME FHU: poll interval {} s",
            (std::clamp)(OME::Config::Get().integrations.fhuPollSeconds, 2, 300));
    }

    void Refresh(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return;
        }
        {
            std::lock_guard lock(g_mutex);
            g_lastPoll.erase(a_actor->GetFormID());
        }
        Poll(a_actor);
    }

    void Poll(RE::Actor* a_actor)
    {
        if (!a_actor || !OME::Integrations::IsActive(OME::Integrations::ID::FHU) || !Resolve()) {
            return;
        }
        const auto actorID = a_actor->GetFormID();
        const auto now = std::chrono::steady_clock::now();
        const auto pollSeconds = static_cast<int>(
            (std::clamp)(OME::Config::Get().integrations.fhuPollSeconds, 2, 300));
        {
            std::lock_guard lock(g_mutex);
            // FHU retention changes on a scene/game-hour scale; polling every
            // few seconds per producer in a crowded cell is unnecessary VM
            // traffic. The interval is configurable (default 30 s) and OStim
            // orgasms force an immediate refresh.
            if (const auto it = g_lastPoll.find(actorID);
                it != g_lastPoll.end() && now - it->second < std::chrono::seconds(pollSeconds)) {
                return;
            }
            g_lastPoll[actorID] = now;
        }

        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        auto* policy = vm->GetObjectHandlePolicy();
        if (!policy) {
            return;
        }
        const auto handle = policy->GetHandleForObject(RE::FormType::Quest, g_quest);
        if (handle == policy->EmptyHandle()) {
            return;
        }

        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<RE::Actor*>(std::move(actor));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new CumCallback(actorID));
        if (!vm->DispatchMethodCall2(handle, RE::BSFixedString(kScript.data()),
                RE::BSFixedString("GetTotalCum"), args, cb)) {
            SKSE::log::debug("OME FHU: GetTotalCum dispatch failed for {:08X}", actorID);
        }
    }

    double BonusFor(RE::Actor* a_actor)
    {
        if (!a_actor || !OME::Integrations::IsActive(OME::Integrations::ID::FHU)) {
            return 0.0;
        }
        float total = 0.0f;
        {
            std::lock_guard lock(g_mutex);
            if (const auto it = g_totalCum.find(a_actor->GetFormID()); it != g_totalCum.end()) {
                total = it->second;
            }
        }
        if (total <= 0.0f) {
            return 0.0;
        }
        const auto& economy = OME::Config::Get().economy;
        const auto bonus = static_cast<double>(total) * (std::max)(0.0, economy.fhuBoostPerUnit);
        return (std::clamp)(bonus, 0.0, (std::max)(0.0, economy.fhuMaxBoostPercent) / 100.0);
    }

    float TotalCumFor(RE::Actor* a_actor)
   {
        if (!a_actor || !OME::Integrations::IsActive(OME::Integrations::ID::FHU)) {
            return 0.0f;
        }
        std::lock_guard lock(g_mutex);
        if (const auto it = g_totalCum.find(a_actor->GetFormID()); it != g_totalCum.end()) {
            return it->second;
        }
        return 0.0f;
    }

    float TotalCum()
    {
        if (!OME::Integrations::IsActive(OME::Integrations::ID::FHU)) {
            return 0.0f;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player ? TotalCumFor(player) : 0.0f;
    }

    void Prune(const std::vector<std::uint32_t>& a_keep)
    {
        const std::unordered_set<std::uint32_t> keep(a_keep.begin(), a_keep.end());
        std::lock_guard lock(g_mutex);
        for (auto it = g_totalCum.begin(); it != g_totalCum.end();) {
            if (keep.contains(it->first)) {
                ++it;
            } else {
                it = g_totalCum.erase(it);
            }
        }
        for (auto it = g_lastPoll.begin(); it != g_lastPoll.end();) {
            if (keep.contains(it->first)) {
                ++it;
            } else {
                it = g_lastPoll.erase(it);
            }
        }
    }
}
