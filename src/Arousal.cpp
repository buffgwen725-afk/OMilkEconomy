// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Arousal.h"

#include "OME/Integrations.h"

#include <RE/A/Actor.h>
#include <RE/B/BSFixedString.h>
#include <RE/I/IFunction.h>
#include <RE/O/ObjectTypeInfo.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <cstring>
#include <utility>

namespace
{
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
}
