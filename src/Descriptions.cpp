// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Descriptions.h"

#include "OME/Items.h"
#include "OME/Locale.h"

#include <RE/B/BSFixedString.h>
#include <RE/T/TESForm.h>
#include <RE/V/VirtualMachine.h>
#include <SKSE/Logger.h>

#include <string>
#include <string_view>
#include <utility>

namespace
{
    bool Available()
    {
        static const bool available = GetModuleHandleW(L"DescriptionFramework.dll") != nullptr;
        return available;
    }

    std::string_view GroupKey(int a_index)
    {
        if (a_index >= 0 && a_index <= 10) {
            return "item.desc.milk";
        }
        switch (a_index) {
        case 11:
            return "item.desc.semen";
        case 12:
            return "item.desc.futanarimilk";
        case 13:
            return "item.desc.futanarisemen";
        case 25:
            return "item.desc.densesemen";
        case 26:
            return "item.desc.densefutanarimilk";
        case 27:
            return "item.desc.densefutanarisemen";
        default:
            return "item.desc.densemilk";  // 14..24 dense milk / race milks
        }
    }

    void Dispatch(const char* a_function, RE::TESForm* a_form, std::string_view a_desc, bool a_withDesc)
    {
        auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        if (!vm || !a_form) {
            return;
        }

        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
        bool dispatched = false;
        if (a_withDesc) {
            const std::string text(a_desc);
            auto* form = a_form;
            auto* args = RE::MakeFunctionArguments<RE::TESForm*, RE::BSFixedString>(
                std::move(form), RE::BSFixedString(text.c_str()));
            dispatched = vm->DispatchStaticCall(
                RE::BSFixedString("DescriptionFramework"), RE::BSFixedString(a_function), args, callback);
        } else {
            auto* form = a_form;
            auto* args = RE::MakeFunctionArguments<RE::TESForm*>(std::move(form));
            dispatched = vm->DispatchStaticCall(
                RE::BSFixedString("DescriptionFramework"), RE::BSFixedString(a_function), args, callback);
        }
        if (!dispatched) {
            SKSE::log::debug("OME: DescriptionFramework.{} dispatch failed", a_function);
        }
    }
}

namespace OME::Descriptions
{
    void Sync()
    {
        if (!Available() || !OME::Items::IsAvailable()) {
            return;
        }

        const bool english = OME::Locale::Language() == "en";
        int        applied = 0;
        for (int i = 0; i < static_cast<int>(OME::Items::ItemCount()); ++i) {
            auto* form = OME::Items::FormAt(i);
            if (!form) {
                continue;
            }
            if (english) {
                // Let the detailed English *_DESC.ini show through.
                Dispatch("ResetDescription", form, {}, false);
            } else {
                const auto desc = OME::Locale::Get(GroupKey(i));
                if (!desc.empty()) {
                    Dispatch("SetDescription", form, desc, true);
                    ++applied;
                }
            }
        }
        SKSE::log::info("OME: Description Framework sync ({}), {}",
            OME::Locale::Language(),
            english ? std::string("static English") : std::to_string(applied) + " translated items");
    }
}
