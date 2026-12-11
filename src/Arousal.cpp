// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Arousal.h"

#include "OME/Integrations.h"

#include <RE/A/Actor.h>
#include <RE/B/BSFixedString.h>
#include <RE/I/IFunction.h>
#include <RE/I/IStackCallbackFunctor.h>
#include <RE/O/ObjectTypeInfo.h>
#include <RE/T/TESForm.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace
{
    std::mutex                            g_arousalMutex;
    std::unordered_map<RE::FormID, float> g_arousalCache;

    class BoostCallback final : public RE::BSScript::IStackCallbackFunctor
    {
    public:
        BoostCallback(RE::FormID a_actorID, float a_fraction) :
            actorID_(a_actorID), fraction_(a_fraction) {}

        void operator()(RE::BSScript::Variable a_result) override
        {
            const float current = a_result.IsFloat() ? a_result.GetFloat() : 0.0f;
            if (current <= 0.0f || fraction_ <= 0.0f) {
                return;
            }
            auto* form = RE::TESForm::LookupByID(actorID_);
            auto* actor = form ? form->As<RE::Actor>() : nullptr;
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!actor || !vm) {
                return;
            }
            auto* actorArg = actor;
            auto amount = current * fraction_;
            auto* args = RE::MakeFunctionArguments<RE::Actor*, float>(
                std::move(actorArg), std::move(amount));
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
            if (!vm->DispatchStaticCall(RE::BSFixedString("OSLArousedNative"),
                    RE::BSFixedString("ModifyArousal"), args, cb)) {
                SKSE::log::debug("OME: OSL conversion arousal dispatch failed for {:08X}", actorID_);
                return;
            }
            SKSE::log::info("OME: OSL conversion arousal {:.1f} -> +{:.1f} (50%) for {:08X}",
                current, amount, actorID_);
        }

        void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

    private:
        RE::FormID actorID_;
        float      fraction_;
    };

    class ArousalCacheCallback final : public RE::BSScript::IStackCallbackFunctor
    {
    public:
        explicit ArousalCacheCallback(RE::FormID a_actorID) :
            actorID_(a_actorID) {}

        void operator()(RE::BSScript::Variable a_result) override
        {
            const float value = a_result.IsFloat() ? a_result.GetFloat() : -1.0f;
            std::lock_guard lock(g_arousalMutex);
            g_arousalCache[actorID_] = value;
        }

        void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

    private:
        RE::FormID actorID_;
    };

    bool HasGlobalFunction(
        RE::BSScript::Internal::VirtualMachine* a_vm, const char* a_script, const char* a_function)
    {
        if (!a_vm) {
            return false;
        }
        RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
        if (!a_vm->GetScriptObjectType1(RE::BSFixedString(a_script), type) || !type) {
            return false;
        }
        const auto  count = type->GetNumGlobalFuncs();
        const auto* funcs = type->GetGlobalFuncIter();
        for (std::uint32_t i = 0; i < count; ++i) {
            if (funcs[i].func) {
                const auto& name = funcs[i].func->GetName();
                if (name.c_str() && std::strcmp(name.c_str(), a_function) == 0) {
                    return true;
                }
            }
        }
        return false;
    }
}

namespace OME::Arousal
{
    bool Available() noexcept
    {
        return OME::Integrations::IsActive(OME::Integrations::ID::OSLAroused);
    }

    void Apply(RE::Actor* a_actor, int a_itemIndex, int a_count) noexcept
    {
        if (!a_actor || a_count <= 0 || !Available()) {
            return;
        }

        // Alcohol-like drinks stir the blood; Dense is stronger, seed is a
        // little stronger than plain milk.
        float amount = 8.0f;
        if (a_itemIndex >= 14 && a_itemIndex <= 24) {
            amount = 15.0f;  // Dense milk / race milks
        } else if (a_itemIndex == 26) {
            amount = 15.0f;  // Dense futanari milk
        } else if (a_itemIndex == 11 || a_itemIndex == 13) {
            amount = 12.0f;  // seed / futanari seed
        } else if (a_itemIndex == 12) {
            amount = 10.0f;  // futanari milk
        } else if (a_itemIndex == 25 || a_itemIndex == 27) {
            amount = 20.0f;  // Dense seed / Dense futanari seed
        }
        amount *= static_cast<float>(a_count);

        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        if (!HasGlobalFunction(vm, "OSLArousedNative", "ModifyArousal")) {
            static bool warned = false;
            if (!warned) {
                warned = true;
                SKSE::log::warn(
                    "OME: OSL Aroused API missing (OSLArousedNative.ModifyArousal). "
                    "Disable SLO Aroused NG and let OSL Aroused overwrite its PEX.");
            }
            return;
        }
        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<RE::Actor*, float>(
            std::move(actor), static_cast<float>(amount));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        if (!vm->DispatchStaticCall(RE::BSFixedString("OSLArousedNative"),
                RE::BSFixedString("ModifyArousal"), args, callback)) {
            SKSE::log::debug("OME: OSL ModifyArousal dispatch failed for {:08X}", a_actor->GetFormID());
            return;
        }
        SKSE::log::info("OME: OSL arousal +{:.0f} for {:08X}", amount, a_actor->GetFormID());
    }

    void Add(RE::Actor* a_actor, float a_amount) noexcept
    {
        if (!a_actor || a_amount <= 0.0f || !Available()) {
            return;
        }
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        if (!HasGlobalFunction(vm, "OSLArousedNative", "ModifyArousal")) {
            return;
        }
        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<RE::Actor*, float>(
            std::move(actor), std::move(a_amount));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        if (!vm->DispatchStaticCall(RE::BSFixedString("OSLArousedNative"),
                RE::BSFixedString("ModifyArousal"), args, callback)) {
            return;
        }
        SKSE::log::debug("OME: OSL discomfort arousal +{:.2f} for {:08X}",
            a_amount, a_actor->GetFormID());
    }

    void BoostPercent(RE::Actor* a_actor, float a_fraction) noexcept
    {
        if (!a_actor || a_fraction <= 0.0f || !Available()) {
            return;
        }
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        if (!HasGlobalFunction(vm, "OSLArousedNative", "GetArousalNoSideEffects") ||
            !HasGlobalFunction(vm, "OSLArousedNative", "ModifyArousal")) {
            static bool warned = false;
            if (!warned) {
                warned = true;
                SKSE::log::warn("OME: OSL Aroused API missing for conversion arousal boost");
            }
            return;
        }
        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<RE::Actor*>(std::move(actor));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(
            new BoostCallback(a_actor->GetFormID(), a_fraction));
        if (!vm->DispatchStaticCall(RE::BSFixedString("OSLArousedNative"),
                RE::BSFixedString("GetArousalNoSideEffects"), args, cb)) {
            SKSE::log::debug("OME: OSL GetArousalNoSideEffects dispatch failed for {:08X}",
                a_actor->GetFormID());
        }
    }

    float CachedArousal(RE::Actor* a_actor) noexcept
    {
        if (!a_actor) {
            return -1.0f;
        }
        std::lock_guard lock(g_arousalMutex);
        const auto it = g_arousalCache.find(a_actor->GetFormID());
        return it != g_arousalCache.end() ? it->second : -1.0f;
    }

    void RefreshArousal(RE::Actor* a_actor) noexcept
    {
        if (!a_actor || !Available()) {
            return;
        }
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm) {
            return;
        }
        if (!HasGlobalFunction(vm, "OSLArousedNative", "GetArousalNoSideEffects")) {
            return;
        }
        auto* actor = a_actor;
        auto* args = RE::MakeFunctionArguments<RE::Actor*>(std::move(actor));
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(
            new ArousalCacheCallback(a_actor->GetFormID()));
        if (!vm->DispatchStaticCall(RE::BSFixedString("OSLArousedNative"),
                RE::BSFixedString("GetArousalNoSideEffects"), args, cb)) {
            SKSE::log::debug(
                "OME: OSL arousal cache dispatch failed for {:08X}",
                a_actor->GetFormID());
        }
    }
}
