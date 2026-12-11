// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Pregnancy.h"

#include <RE/A/Actor.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESFaction.h>
#include <RE/T/TESForm.h>
#include <SKSE/Logger.h>

namespace
{
    // Local FormID inside Fertility Mode.esm, confirmed in the installed ESM.
    constexpr RE::FormID kImmersiveEffectsFactionID = 0x02666B;

    RE::TESFaction* faction_{ nullptr };

    [[nodiscard]] bool isPregnancyRank(std::int8_t a_rank) noexcept
    {
        return (a_rank >= 1 && a_rank <= 100) || a_rank == 120;
    }
}

namespace OME::Pregnancy
{
    void Detect()
    {
        RE::TESFaction* found = nullptr;

        if (auto* handler = RE::TESDataHandler::GetSingleton(); handler) {
            found = handler->LookupForm<RE::TESFaction>(kImmersiveEffectsFactionID, "Fertility Mode.esm");
        }
        if (!found) {
            // Fallback for a renamed load order: the EditorID is unique in the
            // installed FMR ESM and LookupByEditorID is load-order independent.
            found = RE::TESForm::LookupByEditorID<RE::TESFaction>("ImmersiveEffectsFaction");
        }

        faction_ = found;
        if (faction_) {
            SKSE::log::info("OME: FMR ImmersiveEffectsFaction resolved (0x{:08X})", faction_->GetFormID());
        } else {
            SKSE::log::info("OME: FMR ImmersiveEffectsFaction not resolved; pregnancy flag stays false");
        }
    }

    bool IsAvailable() noexcept
    {
        return faction_ != nullptr;
    }

    std::int8_t Rank(RE::Actor* a_actor)
    {
        if (!faction_ || !a_actor) {
            return -1;
        }

        std::int8_t rank = -1;
        a_actor->VisitFactions([&](RE::TESFaction* a_faction, std::int8_t a_rank) {
            if (a_faction == faction_) {
                rank = a_rank;
                return true;  // stop visiting
            }
            return false;
        });
        return rank;
    }

    bool IsPregnant(RE::Actor* a_actor)
    {
        return isPregnancyRank(Rank(a_actor));
    }
}
