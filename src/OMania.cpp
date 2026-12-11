// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/OMania.h"

#include "OME/Integrations.h"
#include "OME/Papyrus.h"

#include <RE/A/Actor.h>
#include <RE/B/BSTSmartPointer.h>
#include <RE/F/FunctionArguments.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <mutex>
#include <string>
#include <unordered_map>

namespace
{
    // OMania exports no C++ API; Papyrus is the natural boundary. C++ dispatches
    // OME_OManiaPush.Push(actor) fire-and-forget (no wait, no VM Update() spin).
    // The Papyrus global reads OMania natives and pushes plain state back through
    // OMilkEconomyNative.PushOManiaState. Cached state is fresh for 12 in-game min.
    constexpr double kFreshGameHours = 0.20;
    constexpr double kDispatchGameHours = 0.20;

    struct ActorCache
    {
        bool   pregnant{ false };
        bool   carrier{ false };
        bool   gestationForm{ false };
        bool   gestatingBaby{ false };
        float  progress{ -1.0f };
        bool   lactating{ false };
        bool   milkForm{ false };
        double pushedAt{ -1000.0 };
        double lastDispatch{ -1000.0 };
    };

    std::mutex                                 mutex_;
    std::unordered_map<RE::FormID, ActorCache> cache_;
    std::string                                version_;
    bool                                       versionProbed_{ false };
    bool                                       available_{ false };

    [[nodiscard]] bool isActive() noexcept
    {
        return OME::Integrations::IsActive(OME::Integrations::ID::OMania) &&
               !OME::Integrations::HasPregnancyConflict();
    }

    class VersionFunctor final : public RE::BSScript::IStackCallbackFunctor
    {
    public:
        void operator()(RE::BSScript::Variable a_result) override
        {
            const auto ver = a_result.IsString() ? std::string(a_result.GetString()) : std::string{};
            std::lock_guard lock(mutex_);
            const bool first = !versionProbed_;
            versionProbed_ = true;
            version_ = ver;
            available_ = !version_.empty();
            if (first) {
                SKSE::log::info("OME: OMania GetVersion()='{}'; bridge {}",
                    version_, available_ ? "available" : "empty/unavailable");
            }
        }

        void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
    };

    void dispatchVersionProbe()
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        auto* args = RE::MakeFunctionArguments();
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new VersionFunctor());
        if (!vm->DispatchStaticCall(RE::BSFixedString("OMania"), RE::BSFixedString("GetVersion"), args, cb)) {
            SKSE::log::warn("OME: OMania.GetVersion dispatch failed");
        }
    }

    void dispatchPush(RE::Actor* a_actor)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !a_actor) {
            return;
        }
        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<RE::Actor*>(std::move(actor));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;  // fire-and-forget
        if (!vm->DispatchStaticCall(RE::BSFixedString("OME_OManiaPush"),
                RE::BSFixedString("Push"), args, cb)) {
            SKSE::log::debug("OME: OME_OManiaPush.Push dispatch failed for {:08X}", a_actor->GetFormID());
        }
    }

    [[nodiscard]] const ActorCache* findCache(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return nullptr;
        }
        const auto it = cache_.find(a_actor->GetFormID());
        return it == cache_.end() ? nullptr : &it->second;
    }
}

namespace OME::OMania
{
    void Detect()
    {
        {
            std::lock_guard lock(mutex_);
            cache_.clear();
            version_.clear();
            versionProbed_ = false;
            available_ = false;
        }

        if (!isActive()) {
            SKSE::log::info("OME: OMania bridge not armed (inactive or FMR conflict)");
            return;
        }

        // Fire-and-forget: callback marks available when OMania responds.
        dispatchVersionProbe();
        SKSE::log::info("OME: OMania Papyrus bridge armed; GetVersion probe dispatched");
    }

    void Poll(RE::Actor* a_actor, double a_now)
    {
        if (!a_actor || !isActive()) {
            return;
        }

        const auto id = a_actor->GetFormID();
        bool shouldDispatch = false;
        {
            std::lock_guard lock(mutex_);
            auto& entry = cache_.try_emplace(id).first->second;
            if ((a_now - entry.lastDispatch) >= kDispatchGameHours) {
                entry.lastDispatch = a_now;
                shouldDispatch = true;
            }
        }

        // Always request a fresh push when stale; Papyrus reads OMania natives
        // and calls OMilkEconomyNative.PushOManiaState back. No C++ wait.
        if (shouldDispatch) {
            dispatchPush(a_actor);
        }
    }

    void ResetCache()
    {
        std::lock_guard lock(mutex_);
        cache_.clear();
    }

    void AcceptPush(RE::Actor* a_actor, bool a_pregnant, bool a_carrier,
        bool a_gestationForm, bool a_gestatingBaby, float a_progress,
        bool a_lactating, bool a_milkForm, double a_now)
    {
        if (!a_actor) {
            return;
        }
        std::lock_guard lock(mutex_);
        auto& entry = cache_[a_actor->GetFormID()];
        entry.pregnant = a_pregnant;
        entry.carrier = a_carrier;
        entry.gestationForm = a_gestationForm;
        entry.gestatingBaby = a_gestatingBaby;
        entry.progress = a_progress;
        entry.lactating = a_lactating;
        entry.milkForm = a_milkForm;
        entry.pushedAt = a_now;
        if (!available_) {
            available_ = true;
            versionProbed_ = true;
            if (version_.empty()) {
                version_ = "push-verified";
            }
        }
    }

    bool IsAvailable() noexcept
    {
        std::lock_guard lock(mutex_);
        return available_;
    }

    std::string_view Version()
    {
        std::lock_guard lock(mutex_);
        return version_;
    }

    bool HasFreshState(RE::Actor* a_actor, double a_now)
    {
        std::lock_guard lock(mutex_);
        const auto* e = findCache(a_actor);
        return e && (a_now - e->pushedAt) <= kFreshGameHours;
    }

    bool IsPregnant(RE::Actor* a_actor)
    {
        if (!a_actor || !isActive()) {
            return false;
        }
        std::lock_guard lock(mutex_);
        if (!available_) {
            return false;
        }
        const auto* e = findCache(a_actor);
        if (!e) {
            return false;
        }
        // P161: real gestation only; IsCarrier/IsInflated are not pregnancy.
        return e->pregnant && !e->carrier && e->gestationForm;
    }

    bool IsGestatingBaby(RE::Actor* a_actor)
    {
        if (!a_actor || !isActive()) {
            return false;
        }
        std::lock_guard lock(mutex_);
        const auto* e = findCache(a_actor);
        if (!e || !available_) {
            return false;
        }
        return e->pregnant && !e->carrier && e->gestationForm && e->gestatingBaby;
    }

    float GetProgress(RE::Actor* a_actor)
    {
        if (!a_actor || !isActive()) {
            return -1.0f;
        }
        std::lock_guard lock(mutex_);
        const auto* e = findCache(a_actor);
        return (e && available_) ? e->progress : -1.0f;
    }

    bool IsLactating(RE::Actor* a_actor)
    {
        if (!a_actor || !isActive()) {
            return false;
        }
        std::lock_guard lock(mutex_);
        const auto* e = findCache(a_actor);
        if (!e || !available_) {
            return false;
        }
        return e->lactating && e->milkForm;
    }
}
