// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Management.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Factions.h"
#include "OME/Features.h"
#include "OME/Info.h"
#include "OME/Locale.h"
#include "OME/Market.h"
#include "OME/NpcTree.h"
#include "OME/State.h"
#include "OME/VanillaSkills.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>
#include <RE/B/BGSLocation.h>
#include <RE/I/ItemRemoveReason.h>
#include <RE/M/MessageBoxMenu.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/S/SendHUDMessage.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectCELL.h>
#include <RE/T/TESObjectMISC.h>
#include <RE/U/UIDepthPriority.h>
#include <RE/W/WarningTypes.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <format>
#include <random>
#include <string>
#include <string_view>

namespace
{
    constexpr double kRefusalHours = 6.0;
    constexpr double kQuotaBonusPerLiter = 5.0;
    constexpr std::array<int, 4> kQuotaChoices{ 0, 5, 10, 20 };
    constexpr double kStandardRefusalChance = 0.05;
    constexpr double kSlaveryRefusalChance = 0.25;
    constexpr double kRefusalIncrease = 0.10;
    constexpr double kThreatRefusalIncrease = 0.15;
    constexpr double kMaxRefusalChance = 0.90;
    constexpr double kSlaveryShareBonus = 0.20;
    constexpr double kRoleProductionBonus = 1.15;
    constexpr double kRoleQualityBonus = 1.15;
    constexpr double kRoleShareBonus = 0.05;
    constexpr double kRoleQuotaBonus = 1.25;

    constexpr std::array<OME::Management::TreeSkillInfo, 21> kTreeSkills{ {
    { 1u << 0, 0, "Manager's Seal", "Purchase chance", 1, 1,
        OME::Management::TreeEffect::PurchaseChance, 2.0f, 0,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Root), 1, 0 },
    { 1u << 1, 1u << 0, "Soft Words", "Refusal chance", 1, 3,
        OME::Management::TreeEffect::RefusalReduction, 0.03f, 1,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Negotiation), 2, 0 },
    { 1u << 2, 1u << 1, "Fair Split", "Player share", 2, 3,
        OME::Management::TreeEffect::ShareBonus, 0.01f, 2,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Negotiation), 3, -1 },
    { 1u << 3, 1u << 1, "Hard Bargain", "Player share", 2, 3,
        OME::Management::TreeEffect::ShareBonus, 0.02f, 3,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Negotiation), 3, 1 },
    { 1u << 10, (1u << 2) | (1u << 3), "Silver Tongue", "Player share", 3, 3,
        OME::Management::TreeEffect::ShareBonus, 0.03f, 10,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Negotiation), 4, 0 },
    { 1u << 4, 1u << 0, "Route Planning", "Quota reward", 1, 3,
        OME::Management::TreeEffect::QuotaBonus, 0.05f, 4,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Logistics), 2, 0 },
    { 1u << 5, 1u << 4, "Bulk Contracts", "Quota reward", 2, 3,
        OME::Management::TreeEffect::QuotaBonus, 0.10f, 5,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Logistics), 3, -1 },
    { 1u << 6, 1u << 4, "Fast Ledger", "Quota reward", 2, 3,
        OME::Management::TreeEffect::QuotaBonus, 0.15f, 6,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Logistics), 3, 1 },
    { 1u << 11, (1u << 5) | (1u << 6), "Supply Master", "Quota reward", 3, 3,
        OME::Management::TreeEffect::QuotaBonus, 0.20f, 11,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Logistics), 4, 0 },
    { 1u << 7, 1u << 0, "Local Contacts", "Purchase chance", 1, 3,
        OME::Management::TreeEffect::PurchaseChance, 2.0f, 7,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Reputation), 2, 0 },
    { 1u << 8, 1u << 7, "Merchant Favor", "Purchase chance", 2, 3,
        OME::Management::TreeEffect::PurchaseChance, 3.0f, 8,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Reputation), 3, -1 },
    { 1u << 9, 1u << 7, "Renowned", "Purchase chance", 2, 3,
        OME::Management::TreeEffect::PurchaseChance, 4.0f, 9,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Reputation), 3, 1 },
    { 1u << 12, (1u << 8) | (1u << 9), "Golden Name", "Purchase chance", 3, 3,
        OME::Management::TreeEffect::PurchaseChance, 5.0f, 12,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Reputation), 4, 0 },
    { 1u << 13, 1u << 0, "Fair Treatment", "Refusal chance", 1, 3,
        OME::Management::TreeEffect::RefusalReduction, 0.02f, 13,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Welfare), 2, 0 },
    { 1u << 14, 1u << 13, "Good Morale", "Player share", 2, 3,
        OME::Management::TreeEffect::ShareBonus, 0.01f, 14,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Welfare), 3, -1 },
    { 1u << 15, 1u << 13, "Loyalty", "Quota reward", 2, 3,
        OME::Management::TreeEffect::QuotaBonus, 0.05f, 15,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Welfare), 3, 1 },
    { 1u << 16, (1u << 14) | (1u << 15), "Household", "Refusal chance", 3, 3,
        OME::Management::TreeEffect::RefusalReduction, 0.05f, 16,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Welfare), 4, 0 },
    { 1u << 17, 1u << 3, "Master Negotiator", "Player share", 3, 1,
        OME::Management::TreeEffect::ShareBonus, 0.04f, 17,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Negotiation), 3, 2 },
    { 1u << 18, 1u << 6, "Caravan Master", "Quota reward", 3, 1,
        OME::Management::TreeEffect::QuotaBonus, 0.25f, 18,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Logistics), 3, 2 },
    { 1u << 19, 1u << 9, "Living Legend", "Purchase chance", 3, 1,
        OME::Management::TreeEffect::PurchaseChance, 6.0f, 19,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Reputation), 3, 2 },
    { 1u << 20, 1u << 15, "Beloved Patron", "Refusal chance", 3, 1,
        OME::Management::TreeEffect::RefusalReduction, 0.06f, 20,
        static_cast<std::uint8_t>(OME::Management::TreeBranch::Welfare), 3, 2 }
} };

    [[nodiscard]] constexpr int treeRankSlot(int a_slot)
    {
        return (std::clamp)(a_slot, 0, 16) * 3;
    }

    struct TreeTotals
    {
        double refusal{ 0.0 };
        double share{ 0.0 };
        double quota{ 0.0 };
        double purchase{ 0.0 };
    };

    [[nodiscard]] std::string localizedRole(const char* a_key,
        const char* a_fallback)
    {
        const auto value = OME::Locale::Get(a_key);
        return value.empty() || value == std::string(a_key) ?
                   std::string(a_fallback) :
                   value;
    }

    void RollQuotaDay(OME::State::ActorState& a_state, double a_now)
    {
        if (!a_state.managedByPlayer) {
            return;
        }
        // 1-based day: 0 remains the "not initialized" sentinel.
        const auto day = static_cast<int>(a_now / 24.0) + 1;
        if (a_state.managedQuotaDay == 0 || day < a_state.managedQuotaDay) {
            a_state.managedQuotaDay = day;
            a_state.managedQuotaSold = 0.0;
            return;
        }
        if (day == a_state.managedQuotaDay) {
            return;
        }
        if (a_state.managedQuotaLiters > 0 &&
            a_state.managedQuotaSold + 1e-6 >=
                static_cast<double>(a_state.managedQuotaLiters)) {
            a_state.managedPendingGold +=
                static_cast<double>(a_state.managedQuotaLiters) *
                kQuotaBonusPerLiter *
                OME::Management::RoleQuotaMultiplier(a_state) *
                OME::Management::TreeQuotaMultiplier();
            // New money earned: allow the collection dialogue again.
            a_state.managedCutTalkUntil = 0.0;
        }
        a_state.managedQuotaDay = day;
        a_state.managedQuotaSold = 0.0;
    }

    [[nodiscard]] double PendingGold(const OME::State::ActorState& a_state)
    {
        return a_state.managedByPlayer && !a_state.managedLocation.empty() ?
                   a_state.managedPendingGold :
                   0.0;
    }

    [[nodiscard]] bool RollChance(int a_percent)
    {
        if (a_percent <= 0) {
            return false;
        }
        if (a_percent >= 100) {
            return true;
        }
        static std::mt19937 rng{ std::random_device{}() };
        std::uniform_int_distribution<int> dist{ 0, 99 };
        return dist(rng) < a_percent;
    }

    [[nodiscard]] bool SkillCheck(int a_skill, int a_dc, int a_fallbackPercent)
    {
        if (const int skill = OME::VanillaSkills::EffectiveSkill(
                static_cast<OME::VanillaSkills::Skill>(a_skill));
            skill >= 0) {
            return skill >= a_dc;
        }
        return RollChance(a_fallbackPercent);
    }

    void Notify(const std::string& a_text)
    {
        RE::SendHUDMessage::ShowHUDMessage(a_text.c_str(), nullptr, false);
    }

    void MarkRefused(std::uint32_t a_formID, double a_now)
    {
        OME::State::Mutate(a_formID,
            [a_now](OME::State::ActorState& a_state) {
                a_state.managedRefusedUntil = a_now + kRefusalHours;
            });
    }

    [[nodiscard]] RE::TESObjectMISC* GoldForm()
    {
        auto* form = RE::TESForm::LookupByID(0x0000000F);
        return form ? form->As<RE::TESObjectMISC>() : nullptr;
    }

    [[nodiscard]] bool IsValidManagedTarget(RE::Actor* a_actor)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return a_actor && a_actor != player && !a_actor->IsDead() &&
               !a_actor->IsChild();
    }

    [[nodiscard]] double MilkPercent(RE::Actor* a_actor)
    {
        return OME::Info::Build(a_actor).fullnessPercent;
    }

    [[nodiscard]] std::string DisplayName(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return "Milk Maid";
        }
        const char* name = a_actor->GetDisplayFullName();
        return name && *name ? name : "Milk Maid";
    }

    struct Approach
    {
        int         skill;
        const char* label;
        const char* verb;
    };

    constexpr std::array<Approach, 6> kApproaches{ {
        { static_cast<int>(OME::VanillaSkills::Skill::Speech), "Persuade", "persuaded" },
        { static_cast<int>(OME::VanillaSkills::Skill::Sneak), "Deceive", "deceived" },
        { static_cast<int>(OME::VanillaSkills::Skill::Speech), "Intimidate", "intimidated" },
        { static_cast<int>(OME::VanillaSkills::Skill::Illusion), "Read her", "read her" },
        { static_cast<int>(OME::VanillaSkills::Skill::Speech), "Entertain", "entertained" },
        { static_cast<int>(OME::VanillaSkills::Skill::OneHanded), "Impress", "impressed" },
    } };

    std::atomic<bool>                    g_assignPending{ false };
    RE::FormID                           g_assignActorID{ 0 };
    std::string                          g_assignLocation;
    std::array<std::string, 4>           g_assignVerbs;
    std::uint8_t                         g_assignOptionCount{ 0 };

    void AssignMessageCallback(std::uint8_t a_button)
    {
        const auto actorID = g_assignActorID;
        auto       location = g_assignLocation;
        const auto verbs = g_assignVerbs;
        const auto optionCount = g_assignOptionCount;
        g_assignPending.store(false, std::memory_order_release);
        g_assignActorID = 0;
        g_assignLocation.clear();

        auto* form = actorID != 0 ? RE::TESForm::LookupByID(actorID) : nullptr;
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        if (!actor || a_button >= optionCount) {
            return;
        }

        const auto name = DisplayName(actor);
        const auto verb = a_button < verbs.size() ? verbs[a_button] : "";
        if (OME::Management::Assign(actor, location)) {
            Notify(std::format("{} is now working in {} ({}).", name,
                location, verb.empty() ? "assigned" : verb));
        } else {
            Notify(std::format("{} cannot be assigned right now.", name));
        }
    }

    [[nodiscard]] bool CreateAssignBox(const std::string& a_text,
        const std::array<std::string, 5>& a_buttons, int a_buttonCount)
    {
        constexpr auto warning = RE::WARNING_TYPES::kInGameMessage;
        constexpr auto depth = RE::UI_DEPTH_PRIORITY::kMessage;
        auto* callback = &AssignMessageCallback;

        switch (a_buttonCount) {
        case 1:
            return RE::MessageBoxMenu::Create(a_text.c_str(), callback, 0,
                warning, depth, a_buttons[0].c_str());
        case 2:
            return RE::MessageBoxMenu::Create(a_text.c_str(), callback, 0,
                warning, depth, a_buttons[0].c_str(), a_buttons[1].c_str());
        case 3:
            return RE::MessageBoxMenu::Create(a_text.c_str(), callback, 0,
                warning, depth, a_buttons[0].c_str(), a_buttons[1].c_str(),
                a_buttons[2].c_str());
        case 4:
            return RE::MessageBoxMenu::Create(a_text.c_str(), callback, 0,
                warning, depth, a_buttons[0].c_str(), a_buttons[1].c_str(),
                a_buttons[2].c_str(), a_buttons[3].c_str());
        case 5:
            return RE::MessageBoxMenu::Create(a_text.c_str(), callback, 0,
                warning, depth, a_buttons[0].c_str(), a_buttons[1].c_str(),
                a_buttons[2].c_str(), a_buttons[3].c_str(),
                a_buttons[4].c_str());
        default:
            return false;
        }
    }

    [[nodiscard]] bool OpenAssignMenu(RE::Actor* a_actor,
        const std::string& a_location)
    {
        if (!a_actor) {
            return false;
        }
        if (g_assignPending.exchange(true, std::memory_order_acq_rel)) {
            return true;
        }

        std::array<std::string, 5> buttons;
        for (auto& verb : g_assignVerbs) {
            verb.clear();
        }

        int optionCount = 0;
        std::array<std::pair<int, const Approach*>, kApproaches.size()> ranked{};
        std::size_t rankedCount = 0;
        for (const auto& approach : kApproaches) {
            const int value = OME::VanillaSkills::EffectiveSkill(
                static_cast<OME::VanillaSkills::Skill>(approach.skill));
            if (value < 25) {
                continue;
            }
            ranked[rankedCount++] = { value, &approach };
        }
        std::sort(ranked.begin(), ranked.begin() + rankedCount,
            [](const auto& a, const auto& b) { return a.first > b.first; });
        const auto approachesToShow = (std::min)(std::size_t{ 4 }, rankedCount);
        for (std::size_t i = 0; i < approachesToShow; ++i) {
            const auto& approach = *ranked[i].second;
            buttons[optionCount] = std::format("{} ({})",
                approach.label, ranked[i].first);
            g_assignVerbs[optionCount] = approach.verb;
            ++optionCount;
        }
        if (optionCount == 0) {
            buttons[optionCount] = "Assign her";
            g_assignVerbs[optionCount] = "assigned";
            ++optionCount;
        }

        const bool hasChoice = optionCount > 1;
        buttons[optionCount] = "Not now";
        ++optionCount;

        const auto name = DisplayName(a_actor);
        const auto text = hasChoice ?
                              std::format(
                                  "Assign {} to {}?\n\nChoose your approach:",
                                  name, a_location) :
                              std::format("Assign {} to {}?", name, a_location);

        g_assignActorID = a_actor->GetFormID();
        g_assignLocation = a_location;
        g_assignOptionCount = static_cast<std::uint8_t>(optionCount - 1);

        if (!CreateAssignBox(text, buttons, optionCount)) {
            g_assignPending.store(false, std::memory_order_release);
            g_assignActorID = 0;
            g_assignLocation.clear();
            g_assignOptionCount = 0;
            return false;
        }
        return true;
    }

    // Contract refusal flow. The maid keeps the money on OK or a failed check;
    // the chance rises so the next collection is more likely to fail.

    void IncreaseRefusalChance(std::uint32_t a_actorID, double a_amount)
    {
        OME::State::Mutate(a_actorID,
            [a_amount](OME::State::ActorState& a_state) {
                a_state.managedRefusalChance = (std::min)(
                    kMaxRefusalChance,
                    a_state.managedRefusalChance + a_amount);
            });
    }

    [[nodiscard]] int RefusalPercent(std::uint32_t a_actorID)
    {
        const auto state = OME::State::Find(a_actorID);
        return state ? static_cast<int>(
                           std::lround(state->managedRefusalChance * 100.0)) :
                       0;
    }

}

namespace OME::Management
{
    void Reset()
    {
        g_assignPending.store(false, std::memory_order_release);
        g_assignActorID = 0;
        g_assignLocation.clear();
        g_assignOptionCount = 0;
        for (auto& verb : g_assignVerbs) {
            verb.clear();
        }

    }

    Role RoleOf(const State::ActorState& a_state)
    {
        if (!a_state.managedByPlayer) {
            return Role::None;
        }
        switch (a_state.managedRole) {
        case 1:
            return Role::Dairy;
        case 2:
            return Role::Quality;
        case 3:
            return Role::Market;
        default:
            return Role::None;
        }
    }

    double RoleProductionMultiplier(const State::ActorState& a_state)
    {
        return RoleOf(a_state) == Role::Dairy ? kRoleProductionBonus : 1.0;
    }

    double RoleQualityMultiplier(const State::ActorState& a_state)
    {
        return RoleOf(a_state) == Role::Quality ? kRoleQualityBonus : 1.0;
    }

    double RoleShareBonus(const State::ActorState& a_state)
    {
        return RoleOf(a_state) == Role::Market ? kRoleShareBonus : 0.0;
    }

    double RoleQuotaMultiplier(const State::ActorState& a_state)
    {
        return RoleOf(a_state) == Role::Market ? kRoleQuotaBonus : 1.0;
    }

    std::string RoleLabel(Role a_role)
    {
        switch (a_role) {
        case Role::Dairy:
            return localizedRole("management.role.dairy", "Dairy contract");
        case Role::Quality:
            return localizedRole("management.role.quality",
                "Quality contract");
        case Role::Market:
            return localizedRole("management.role.market", "Market contract");
        default:
            return localizedRole("management.role.none", "No contract");
        }
    }

    std::string ContractKindLabel(ContractKind a_kind)
    {
        switch (a_kind) {
        case ContractKind::Supply:
            return localizedRole("management.contract.supply", "Supply");
        case ContractKind::Quality:
            return localizedRole("management.contract.quality", "Quality");
        case ContractKind::Market:
            return localizedRole("management.contract.market", "Market");
        default:
            return localizedRole("management.contract.none", "No objective");
        }
    }

    std::span<const TreeSkillInfo> TreeSkills()
    {
        return kTreeSkills;
    }

    namespace
    {
        [[nodiscard]] const OME::State::ActorState* playerState()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player) {
                return nullptr;
            }
            static OME::State::ActorState fallback;
            const auto found = OME::State::Find(player->GetFormID());
            if (!found) {
                return nullptr;
            }
            fallback = *found;
            return &fallback;
        }

        [[nodiscard]] TreeTotals treeTotals()
        {
            TreeTotals totals;
            const auto* state = playerState();
            if (!state) {
                return totals;
            }
            for (const auto& skill : kTreeSkills) {
                if ((state->managementNodes & skill.bit) == 0) {
                    continue;
                }
                const int rank = OME::Management::TreeRankOf(
                    skill, state->managementNodes, state->managementRanks);
                if (rank <= 0) {
                    continue;
                }
                switch (skill.effect) {
                case OME::Management::TreeEffect::RefusalReduction:
                    totals.refusal += skill.perRank * rank;
                    break;
                case OME::Management::TreeEffect::ShareBonus:
                    totals.share += skill.perRank * rank;
                    break;
                case OME::Management::TreeEffect::QuotaBonus:
                    totals.quota += skill.perRank * rank;
                    break;
                case OME::Management::TreeEffect::PurchaseChance:
                    totals.purchase += skill.perRank * rank;
                    break;
                }
            }
            return totals;
        }

        void awardManagementPoint()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player) {
                return;
            }
            OME::State::Mutate(player->GetFormID(),
                [](OME::State::ActorState& a_state) {
                    ++a_state.managementPoints;
                    ++a_state.managementEarned;
                });
        }
    }

    int ManagementPoints()
    {
        const auto* state = playerState();
        return state ? state->managementPoints : 0;
    }

    int ManagementEarned()
    {
        const auto* state = playerState();
        return state ? state->managementEarned : 0;
    }

    int TreeRank(std::uint32_t a_slot)
    {
        const auto* state = playerState();
        if (!state || a_slot >= OME::Management::kRankedTreeSlots) {
            return 0;
        }
        return static_cast<int>(
            (state->managementRanks >> treeRankSlot(static_cast<int>(a_slot))) & 0x7u);
    }

    int TreeRankOf(const TreeSkillInfo& a_skill, std::uint32_t a_nodes,
        std::uint64_t a_ranks)
    {
        if (a_skill.slot >= OME::Management::kRankedTreeSlots) {
            return (a_nodes & a_skill.bit) != 0 ? 1 : 0;
        }
        return static_cast<int>(
            (a_ranks >> treeRankSlot(a_skill.slot)) & 0x7u);
    }

    std::uint32_t TreeNodes()
    {
        const auto* state = playerState();
        return state ? state->managementNodes : 0;
    }

    std::uint64_t TreeRanks()
    {
        const auto* state = playerState();
        return state ? state->managementRanks : 0;
    }

    bool UnlockTreeSkill(std::uint32_t a_id)
    {
        if (a_id >= kTreeSkills.size()) {
            return false;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        bool unlocked = false;
        const auto& skill = kTreeSkills[a_id];
        OME::State::Mutate(player->GetFormID(),
            [&](OME::State::ActorState& a_state) {
                if ((a_state.managementNodes & skill.bit) == 0) {
                    if (skill.prerequisite != 0 &&
                        (a_state.managementNodes & skill.prerequisite) !=
                            skill.prerequisite) {
                        return;
                    }
                    if (a_state.managementPoints < skill.cost) {
                        return;
                    }
                    a_state.managementPoints -= skill.cost;
                    a_state.managementNodes |= skill.bit;
                    if (skill.slot < OME::Management::kRankedTreeSlots) {
                        const int shift = treeRankSlot(skill.slot);
                        a_state.managementRanks =
                            (a_state.managementRanks &
                                ~(std::uint64_t{ 7 } << shift)) |
                            (std::uint64_t{ 1 } << shift);
                    }
                    unlocked = true;
                    return;
                }
                const int rank = OME::Management::TreeRankOf(
                    skill, a_state.managementNodes, a_state.managementRanks);
                if (rank >= skill.maxRank ||
                    a_state.managementPoints < skill.cost) {
                    return;
                }
                a_state.managementPoints -= skill.cost;
                if (skill.slot < OME::Management::kRankedTreeSlots) {
                    const int shift = treeRankSlot(skill.slot);
                    a_state.managementRanks =
                        (a_state.managementRanks &
                            ~(std::uint64_t{ 7 } << shift)) |
                        (static_cast<std::uint64_t>(rank + 1) << shift);
                }
                unlocked = true;
            });
        return unlocked;
    }

    double TreeRefusalReduction()
    {
        return treeTotals().refusal;
    }

    double TreeShareBonus()
    {
        return treeTotals().share;
    }

    double TreeQuotaMultiplier()
    {
        return 1.0 + treeTotals().quota;
    }

    double TreePurchaseChanceBonus()
    {
        return treeTotals().purchase;
    }

    int BestManagementSkill()
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0;
        }
        int best = -1;
        for (const int skill : {
                 static_cast<int>(OME::VanillaSkills::Skill::Speech),
                 static_cast<int>(OME::VanillaSkills::Skill::Sneak),
                 static_cast<int>(OME::VanillaSkills::Skill::Illusion),
                 static_cast<int>(OME::VanillaSkills::Skill::OneHanded) }) {
            const int value = OME::VanillaSkills::EffectiveSkill(
                static_cast<OME::VanillaSkills::Skill>(skill));
            if (value > best) {
                best = value;
            }
        }
        return best;
    }

    double PlayerShareFraction(std::uint32_t a_qualityTier,
        std::uint64_t a_traits, double a_treeShare)
    {
        const int    skill = BestManagementSkill();
        const double skillValue = skill >= 0 ?
                                      (std::clamp)(static_cast<double>(skill), 0.0, 100.0) :
                                      0.0;
        const auto   tier = (std::min)(a_qualityTier, 4u);

        double bloodlineShare = 0.0;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            const auto playerState = State::InspectBloodline(
                player->GetFormID());
            if (playerState.exists) {
                bloodlineShare = Bloodline::ShareBonus(
                    playerState.path, playerState.ranks,
                    playerState.maleRanks);
            }
        }

        const double share = 0.35 + 0.05 * static_cast<double>(tier) +
                             0.003 * skillValue +
                             Traits::ShareBonus(a_traits) +
                             bloodlineShare + a_treeShare + TreeShareBonus();
        return (std::clamp)(share, 0.25, 0.75);
    }

    bool IsFollower(RE::Actor* a_actor)
    {
        return a_actor && a_actor->IsPlayerTeammate();
    }

    std::string LocationName(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return "Unknown";
        }
        if (auto* location = a_actor->GetCurrentLocation()) {
            if (const char* name = location->GetName(); name && *name) {
                return name;
            }
        }
        if (auto* cell = a_actor->GetParentCell()) {
            if (const char* name = cell->GetName(); name && *name) {
                return name;
            }
        }
        return "Skyrim";
    }

    Info GetInfo(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return {};
        }
        Info info;
        if (!a_actor) {
            return info;
        }
        const auto id = a_actor->GetFormID();
        TickQuota(id, OME::State::CurrentGameTime());
        const auto state = OME::State::Find(id);
        if (!state || !state->managedByPlayer) {
            return info;
        }

        info.managed = true;
        info.follower = IsFollower(a_actor);
        info.location = state->managedLocation;
        info.since = state->managedSince;
        info.lastCollected = state->managedLastCollected;
        info.pendingGold = PendingGold(*state);
        info.traits = state->traits;
        info.quotaLiters = state->managedQuotaLiters;
        info.quotaSold = state->managedQuotaSold;
        info.role = state->managedRole;
        info.contractType = state->managedContractType;
        info.contractKind = state->managedContractKind;
        info.contractTarget = state->managedContractTarget;
        info.contractProgress = state->managedContractProgress;
        info.contractDeadline = state->managedContractDeadline;
        info.contractReward = state->managedContractReward;
        info.contractRenewals = state->managedContractRenewals;
        info.refusalChance = state->managedRefusalChance;
        info.vendorSkill = state->vendorSkill;
        info.morale = state->managedMorale;
        return info;
    }

    std::vector<Entry> ListManaged()
    {
        if (!OME::Features::SecondaryEnabled()) {
            return {};
        }
        std::vector<Entry> out;
        const auto now = OME::State::CurrentGameTime();
        for (const auto id : OME::State::Actors()) {
            const auto before = OME::State::InspectManagement(id);
            if (!before.exists || !before.managed) {
                continue;
            }
            TickQuota(id, now);
            const auto state = OME::State::InspectManagement(id);
            if (!state.exists || !state.managed) {
                continue;
            }
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
            const double pending = !state.managedLocation.empty() ?
                                       state.pendingGold :
                                       0.0;
            out.push_back({ id, actor && IsFollower(actor),
                state.managedLocation, pending, state.traits,
                state.quotaLiters, state.quotaSold, true, state.role,
                state.contractType, state.contractKind, state.contractTarget,
                state.contractProgress, state.contractDeadline,
                state.contractReward, state.contractRenewals,
                state.refusalChance, state.vendorSkill,
                state.morale });
        }
        std::sort(out.begin(), out.end(),
            [](const Entry& a_left, const Entry& a_right) {
                return a_left.formID < a_right.formID;
            });
        return out;
    }

    std::vector<Entry> ListAllMaids()
    {
        if (!OME::Features::SecondaryEnabled()) {
            return {};
        }
        std::vector<Entry> out;
        const auto now = OME::State::CurrentGameTime();
        const auto playerID = RE::PlayerCharacter::GetSingleton() ?
                                  RE::PlayerCharacter::GetSingleton()->GetFormID() :
                                  0;
        for (const auto id : OME::State::Actors()) {
            if (id == playerID) {
                continue;
            }
            const auto before = OME::State::InspectManagement(id);
            if (!before.exists) {
                continue;
            }
            const bool managed = before.managed;
            const bool knownMaid = before.isMilkMaid ||
                                   before.npcTreeVersion != 0 ||
                                   before.npcMilkNodes != 0 ||
                                   before.npcSemenNodes != 0;
            if (!knownMaid) {
                continue;
            }
            if (managed) {
                TickQuota(id, now);
            }
            const auto state = OME::State::InspectManagement(id);
            if (!state.exists ||
                (!state.isMilkMaid && !state.managed &&
                    state.npcTreeVersion == 0)) {
                continue;
            }
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
            std::string location = state.managedLocation;
            if (location.empty() && actor) {
                location = LocationName(actor);
            }
            const double pending =
                state.managed && !state.managedLocation.empty() ?
                    state.pendingGold :
                    0.0;
            out.push_back({ id, actor && IsFollower(actor), location,
                pending, state.traits, state.quotaLiters,
                state.quotaSold, managed, state.role, state.contractType,
                state.contractKind, state.contractTarget,
                state.contractProgress, state.contractDeadline,
                state.contractReward, state.contractRenewals,
                state.refusalChance, state.vendorSkill, state.morale });
        }
        std::sort(out.begin(), out.end(),
            [](const Entry& a_left, const Entry& a_right) {
                if (a_left.managed != a_right.managed) {
                    return a_left.managed;
                }
                return a_left.formID < a_right.formID;
            });
        return out;
    }

    bool Recruit(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return false;
        }
        if (!IsValidManagedTarget(a_actor)) {
            return false;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state || !state->isMilkMaid) {
            return false;
        }
        const auto now = OME::State::CurrentGameTime();
        OME::State::Mutate(a_actor->GetFormID(),
            [now](OME::State::ActorState& a_state) {
                a_state.managedByPlayer = true;
                a_state.managedRole = 0;
                a_state.managedLocation.clear();
                a_state.managedPendingGold = 0.0;
                a_state.managedSince = now;
                a_state.managedLastCollected = now;
                a_state.managedRefusedUntil = 0.0;
                a_state.managedContractType = 0;
                a_state.managedRefusalChance = kStandardRefusalChance;
                a_state.managedCutTalkUntil = 0.0;
            });
        SKSE::log::info("OME: management recruited {:08X}", a_actor->GetFormID());
        OME::Factions::SetManaged(a_actor, true);
        OME::Factions::SetPaymentRefused(a_actor, false);
        OME::Factions::SyncCut(a_actor);
        return true;
    }

    bool Assign(RE::Actor* a_actor, std::string_view a_location,
        bool a_allowRelocation)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return false;
        }
        if (!IsValidManagedTarget(a_actor)) {
            return false;
        }

        const auto ownLocation = LocationName(a_actor);
        std::string target = a_location.empty() ?
                                 ownLocation :
                                 std::string(a_location);
        if (!IsFollower(a_actor) && target != ownLocation &&
            !a_allowRelocation) {
            SKSE::log::info(
                "OME: management kept {:08X} at '{}' (non-follower relocation ignored)",
                a_actor->GetFormID(), ownLocation);
            target = ownLocation;
        }

        bool changed = false;
        OME::State::Mutate(a_actor->GetFormID(),
            [&target, &changed](OME::State::ActorState& a_state) {
                if (!a_state.managedByPlayer) {
                    return;
                }
                changed = true;
                a_state.managedLocation = target;
                a_state.managedRefusedUntil = 0.0;
            });
        if (changed) {
            SKSE::log::info("OME: management assigned {:08X} to '{}'",
                a_actor->GetFormID(), target);
        }
        return changed;
    }

    bool AssignHere(std::uint32_t a_formID)
    {
        if (!OME::Features::SecondaryEnabled() || a_formID == 0) {
            return false;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        const auto target = LocationName(player);
        bool changed = false;
        OME::State::Mutate(a_formID,
            [&target, &changed](OME::State::ActorState& a_state) {
                if (!a_state.managedByPlayer) {
                    return;
                }
                changed = true;
                a_state.managedLocation = target;
                a_state.managedRefusedUntil = 0.0;
            });
        if (changed) {
            SKSE::log::info(
                "OME: management posted contract {:08X} at '{}' (venue label, no teleport)",
                a_formID, target);
        }
        return changed;
    }

    bool AssignHere(RE::Actor* a_actor)
    {
        return a_actor && AssignHere(a_actor->GetFormID());
    }

    void SetCutTalkCooldown(RE::Actor* a_actor, double a_now)
    {
        if (!a_actor) {
            return;
        }
        const double hours = static_cast<double>(
            (std::max)(0, OME::Config::Get().economy.cutTalkCooldownHours));
        if (hours <= 0.0) {
            return;
        }
        OME::State::Mutate(a_actor->GetFormID(),
            [a_now, hours](OME::State::ActorState& a_state) {
                a_state.managedCutTalkUntil = a_now + hours;
            });
    }

    int Collect(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0;
        }
        if (!IsValidManagedTarget(a_actor)) {
            return 0;
        }
        const auto now = OME::State::CurrentGameTime();
        TickQuota(a_actor->GetFormID(), now);
        int amount = 0;
        OME::State::Mutate(a_actor->GetFormID(),
            [now, &amount](OME::State::ActorState& a_state) {
                if (!a_state.managedByPlayer || a_state.managedLocation.empty()) {
                    return;
                }
                amount = static_cast<int>(std::floor(a_state.managedPendingGold));
                if (amount > 0) {
                    a_state.managedPendingGold -= static_cast<double>(amount);
                    a_state.managedLastCollected = now;
                }
            });
        OME::Factions::SyncCut(a_actor);
        if (amount <= 0) {
            return 0;
        }
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            if (auto* gold = GoldForm()) {
                player->AddObjectToContainer(gold, nullptr, amount, nullptr);
            }
        }
        SKSE::log::info("OME: management collected {} gold from {:08X}",
            amount, a_actor->GetFormID());
        return amount;
    }

    CollectOutcome TryCollect(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() ||
            !IsValidManagedTarget(a_actor)) {
            return {};
        }
        const auto id = a_actor->GetFormID();
        const auto now = OME::State::CurrentGameTime();
        TickQuota(id, now);
        const auto state = OME::State::Find(id);
        if (!state || !state->managedByPlayer ||
            state->managedLocation.empty()) {
            return {};
        }
        if (OME::Factions::IsPaymentRefused(a_actor)) {
            OME::Factions::SyncCut(a_actor);
            Notify("She is still refusing. Talk to her about your cut.");
            return { CollectResult::Refused, 0 };
        }
        const int pending =
            static_cast<int>(std::floor(state->managedPendingGold));
        if (pending <= 0) {
            return {};
        }
        const int chance = static_cast<int>(std::lround(
            (std::max)(0.0,
                state->managedRefusalChance - TreeRefusalReduction()) * 100.0));
        const bool refused = RollChance(chance);
        SKSE::log::info(
            "OME: collect {:08X}: pending={} refusalChance={}% roll={}",
            id, pending, chance, refused ? "refused" : "paid");
        if (refused) {
            OME::Factions::SetPaymentRefused(a_actor, true);
            OME::Factions::SyncCut(a_actor);
            Notify("She refuses to hand over the money. Talk to her.");
            return { CollectResult::Refused, 0 };
        }
        const int gold = Collect(a_actor);
        return { gold > 0 ? CollectResult::Paid : CollectResult::Nothing,
            gold };
    }

    CollectDialogueResult TryCollectDialogue(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() ||
            !IsValidManagedTarget(a_actor)) {
            return CollectDialogueResult::Nothing;
        }
        const auto id = a_actor->GetFormID();
        const auto now = OME::State::CurrentGameTime();
        TickQuota(id, now);
        const auto state = OME::State::Find(id);
        if (!state || !state->managedByPlayer ||
            state->managedLocation.empty()) {
            return CollectDialogueResult::Nothing;
        }
        const int pending =
            static_cast<int>(std::floor(state->managedPendingGold));
        if (pending <= 0) {
            OME::Factions::SyncCut(a_actor);
            return CollectDialogueResult::Nothing;
        }
        OME::Factions::SetCollectPaid(a_actor, false);
        const int chance = static_cast<int>(std::lround(
            (std::max)(0.0,
                state->managedRefusalChance - TreeRefusalReduction()) * 100.0));
        const bool alreadyRefused =
            OME::Factions::IsPaymentRefused(a_actor);
        const bool refused = alreadyRefused || RollChance(chance);
        SKSE::log::info(
            "OME: dialogue collect {:08X}: pending={} refusalChance={}% alreadyRefused={} result={}",
            id, pending, chance, alreadyRefused,
            refused ? "refused" : "paid");
        if (refused) {
            OME::Factions::SetPaymentRefused(a_actor, true);
            SetCutTalkCooldown(a_actor, now);
            OME::Factions::SyncCut(a_actor);
            return CollectDialogueResult::Refused;
        }
        const int gold = Collect(a_actor);
        OME::Factions::SetPaymentRefused(a_actor, false);
        OME::Factions::SetCollectPaid(a_actor, true);
        SetCutTalkCooldown(a_actor, now);
        OME::Factions::SyncCut(a_actor);
        SKSE::log::info("OME: dialogue collect {:08X}: paid {} gold",
            id, gold);
        return CollectDialogueResult::Paid;
    }

    bool ClearCollectPaid(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        OME::Factions::SetCollectPaid(a_actor, false);
        return true;
    }

    bool ScoldMaid(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() ||
            !IsValidManagedTarget(a_actor)) {
            return false;
        }
        const auto id = a_actor->GetFormID();
        const auto now = OME::State::CurrentGameTime();
        const auto state = OME::State::Find(id);
        if (!state || !state->managedByPlayer ||
            state->managedPendingGold <= 0.01 ||
            now < state->managedWorkTalkUntil) {
            return false;
        }
        const auto& economy = OME::Config::Get().economy;
        OME::State::Mutate(id,
            [&economy, now](OME::State::ActorState& a_state) {
                a_state.managedRefusalChance = (std::max)(0.0,
                    a_state.managedRefusalChance -
                        economy.scoldRefusalReduction);
                a_state.vendorSkill = (std::max)(0,
                    a_state.vendorSkill - static_cast<int>(std::lround(
                        economy.scoldVendorSkillLoss)));
                a_state.managedMorale = (std::max)(0.0,
                    a_state.managedMorale - 10.0);
                a_state.managedWorkTalkUntil = now + static_cast<double>(
                    (std::max)(0, economy.workTalkCooldownHours));
            });
        OME::Factions::SyncCut(a_actor);
        const auto updated = OME::State::Find(id);
        SKSE::log::info(
            "OME: scolded {:08X}; refusal={}% sales={} morale={:.0f}",
            id, RefusalPercent(id), updated ? updated->vendorSkill : 0,
            updated ? updated->managedMorale : 0.0);
        Notify(std::format(
            "You scold {}. Refusal chance is now {}%; sales skill {}.",
            DisplayName(a_actor), RefusalPercent(id),
            updated ? updated->vendorSkill : 0));
        return true;
    }

    bool RewardMaid(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() ||
            !IsValidManagedTarget(a_actor)) {
            return false;
        }
        const auto id = a_actor->GetFormID();
        const auto now = OME::State::CurrentGameTime();
        const auto state = OME::State::Find(id);
        if (!state || !state->managedByPlayer ||
            state->managedPendingGold <= 0.01 ||
            now < state->managedWorkTalkUntil) {
            return false;
        }
        const auto& economy = OME::Config::Get().economy;
        const int cost = (std::max)(0, economy.rewardGoldCost);
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || (cost > 0 && player->GetGoldAmount() < cost)) {
            Notify("You do not have enough gold for the bonus.");
            return false;
        }
        if (cost > 0) {
            if (auto* gold = GoldForm()) {
                (void)player->RemoveItem(gold, cost,
                    RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            }
        }
        OME::State::Mutate(id,
            [&economy, now](OME::State::ActorState& a_state) {
                a_state.managedRefusalChance = (std::max)(0.0,
                    a_state.managedRefusalChance -
                        economy.rewardRefusalReduction);
                a_state.vendorSkill = (std::min)(
                    economy.npcVendorSkillMax,
                    a_state.vendorSkill + static_cast<int>(std::lround(
                        economy.rewardVendorSkillGain)));
                a_state.managedMorale = (std::min)(100.0,
                    a_state.managedMorale + 10.0);
                a_state.managedWorkTalkUntil = now + static_cast<double>(
                    (std::max)(0, economy.workTalkCooldownHours));
            });
        OME::Factions::SyncCut(a_actor);
        const auto updated = OME::State::Find(id);
        SKSE::log::info(
            "OME: rewarded {:08X} with {} gold; refusal={}% sales={} morale={:.0f}",
            id, cost, RefusalPercent(id), updated ? updated->vendorSkill : 0,
            updated ? updated->managedMorale : 0.0);
        Notify(std::format(
            "You reward {} with {} gold. Refusal chance is now {}%; sales skill {}.",
            DisplayName(a_actor), cost, RefusalPercent(id),
            updated ? updated->vendorSkill : 0));
        return true;
    }

    bool AskMarketInfo(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return false;
        }
        constexpr int kDc = 40;
        constexpr int kFallback = 30;
        if (!SkillCheck(static_cast<int>(OME::VanillaSkills::Skill::Speech), kDc, kFallback)) {
            Notify("She shrugs. 'Ask someone who cares.'");
            return false;
        }
        const auto location = LocationName(a_actor);
        const auto city = OME::Market::FromLocation(location);
        const auto now = OME::State::CurrentGameTime();
        const double price = OME::Market::PriceMultiplier(city);
        const double saturation =
            OME::Market::SaturationMultiplier(city, now);
        const double milk = OME::Market::DemandTrend(city, true, now);
        const double semen = OME::Market::DemandTrend(city, false, now);
        const auto vendorType = OME::Market::VendorTypeOf(a_actor);
        const double vendorMultiplier =
            OME::Market::VendorTypePriceMultiplier(vendorType);
        const bool prefersMilk =
            OME::Market::BuyerPreference(a_actor, true) >=
            OME::Market::BuyerPreference(a_actor, false);
        Notify(std::format(
            "{}: {} pays x{:.2f}; supply -{:.0f}%; demand milk {:+.0f}%, seed {:+.0f}%. {} (x{:.2f}); prefers {}.",
            DisplayName(a_actor), OME::Market::CityName(city), price,
            (1.0 - saturation) * 100.0, milk, semen,
            OME::Market::VendorTypeName(vendorType), vendorMultiplier,
            prefersMilk ? "milk" : "seed"));
        SKSE::log::info(
            "OME: market info {:08X}: city={} price={:.2f} supply={:.2f} milk={:.0f} semen={:.0f} vendor={} vendorMult={:.2f} prefersMilk={}",
            a_actor->GetFormID(), OME::Market::CityName(city), price,
            saturation, milk, semen, OME::Market::VendorTypeName(vendorType),
            vendorMultiplier, prefersMilk);
        return true;
    }

    bool RefusePaymentOK(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() ||
            !IsValidManagedTarget(a_actor) ||
            !OME::Factions::IsPaymentRefused(a_actor)) {
            return false;
        }
        IncreaseRefusalChance(a_actor->GetFormID(), kRefusalIncrease);
        OME::State::Mutate(a_actor->GetFormID(),
            [](OME::State::ActorState& a_state) {
                a_state.managedPendingGold = 0.0;
            });
        OME::Factions::SetPaymentRefused(a_actor, false);
        SetCutTalkCooldown(a_actor, OME::State::CurrentGameTime());
        OME::Factions::SyncCut(a_actor);
        SKSE::log::info(
            "OME: refusal OK {:08X}: pending discarded, chance={}%",
            a_actor->GetFormID(), RefusalPercent(a_actor->GetFormID()));
        Notify(std::format(
            "You let it go. {} keeps the money; refusal chance is now {}%.",
            DisplayName(a_actor), RefusalPercent(a_actor->GetFormID())));
        return true;
    }

    bool RefusePaymentCheck(RE::Actor* a_actor, int a_skill)
    {
        if (!OME::Features::SecondaryEnabled() ||
            !IsValidManagedTarget(a_actor) ||
            !OME::Factions::IsPaymentRefused(a_actor)) {
            return false;
        }
        const auto id = a_actor->GetFormID();
        const auto state = OME::State::Find(id);
        if (!state || !state->managedByPlayer) {
            return false;
        }
        const int chance = static_cast<int>(
            std::lround(state->managedRefusalChance * 100.0));
        const int dc = 50 + chance / 2;
        const int fallback = (std::max)(20, 60 - chance / 2);
        int socialSkill = static_cast<int>(OME::VanillaSkills::Skill::Speech);
        switch (a_skill) {
        case 1:
            socialSkill = static_cast<int>(OME::VanillaSkills::Skill::Speech);
            break;
        case 2:
            socialSkill = static_cast<int>(OME::VanillaSkills::Skill::Sneak);
            break;
        case 3:
            socialSkill = static_cast<int>(OME::VanillaSkills::Skill::Illusion);
            break;
        default:
            break;
        }
        const bool success = SkillCheck(socialSkill, dc, fallback);
        SKSE::log::info(
            "OME: refusal check {:08X}: skill={} dc={} fallback={} -> {}",
            id, a_skill, dc, fallback, success ? "success" : "failure");
        if (success) {
            const int gold = Collect(a_actor);
            OME::Factions::SetPaymentRefused(a_actor, false);
            SetCutTalkCooldown(a_actor, OME::State::CurrentGameTime());
            OME::Factions::SyncCut(a_actor);
            Notify(std::format("{} hands over {} gold.",
                DisplayName(a_actor), gold));
            return true;
        }
        IncreaseRefusalChance(id,
            a_skill == 1 ? kThreatRefusalIncrease : kRefusalIncrease);
        SetCutTalkCooldown(a_actor, OME::State::CurrentGameTime());
        OME::Factions::SyncCut(a_actor);
        Notify(std::format("{} still refuses.", DisplayName(a_actor)));
        return false;
    }

    namespace
    {
        void configureContract(OME::State::ActorState& a_state,
            ContractKind a_kind, double a_now)
        {
            a_state.managedContractKind =
                static_cast<std::uint8_t>(a_kind);
            a_state.managedContractProgress = 0.0;
            a_state.managedContractRenewals = 0;
            switch (a_kind) {
            case ContractKind::Supply:
                a_state.managedContractTarget = 10.0;
                a_state.managedContractReward = 100;
                break;
            case ContractKind::Quality:
                a_state.managedContractTarget = 3.0;
                a_state.managedContractReward = 120;
                break;
            case ContractKind::Market:
                a_state.managedContractTarget = 200.0;
                a_state.managedContractReward = 150;
                break;
            default:
                a_state.managedContractTarget = 0.0;
                a_state.managedContractReward = 0;
                a_state.managedContractDeadline = 0.0;
                return;
            }
            a_state.managedContractDeadline =
                (std::floor(a_now / 24.0) + 1.0) * 24.0;
        }

        void tickContract(std::uint32_t a_actorID, double a_now)
        {
            const auto state = OME::State::Find(a_actorID);
            if (!state || !state->managedByPlayer ||
                state->managedContractKind == 0 ||
                state->managedContractDeadline <= 0.0 ||
                a_now < state->managedContractDeadline) {
                return;
            }
            bool completed = false;
            bool changed = false;
            bool awardPoint = false;
            OME::State::Mutate(a_actorID,
                [a_now, &completed, &changed, &awardPoint](OME::State::ActorState& a_state) {
                    if (a_state.managedContractKind == 0 ||
                        a_state.managedContractDeadline <= 0.0 ||
                        a_now < a_state.managedContractDeadline) {
                        return;
                    }
                    completed = a_state.managedContractProgress + 1e-6 >=
                                a_state.managedContractTarget;
                    if (completed) {
                        a_state.managedPendingGold +=
                            static_cast<double>(a_state.managedContractReward);
                        a_state.managedMorale =
                            (std::min)(100.0, a_state.managedMorale + 5.0);
                        awardPoint = true;
                    } else {
                        a_state.managedMorale =
                            (std::max)(0.0, a_state.managedMorale - 8.0);
                        a_state.managedRefusalChance = (std::min)(
                            kMaxRefusalChance,
                            a_state.managedRefusalChance + 0.05);
                    }
                    ++a_state.managedContractRenewals;
                    a_state.managedContractProgress = 0.0;
                    a_state.managedContractDeadline =
                        (std::floor(a_now / 24.0) + 1.0) * 24.0;
                    changed = true;
                });
            if (awardPoint) {
                awardManagementPoint();
            }
            if (changed) {
                if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_actorID)) {
                    OME::Factions::SyncCut(actor);
                }
                SKSE::log::info(
                    "OME: contract {:08X} {} (progress {:.1f}/{:.1f})",
                    a_actorID, completed ? "completed" : "failed",
                    state->managedContractProgress,
                    state->managedContractTarget);
            }
        }
    }

    void TickQuota(std::uint32_t a_actorID, double a_now)
    {        if (!OME::Features::SecondaryEnabled()) {
            return;
        }
        const auto state = OME::State::Find(a_actorID);
        if (!state || !state->managedByPlayer) {
            return;
        }
        tickContract(a_actorID, a_now);
        const auto day = static_cast<int>(a_now / 24.0) + 1;
        if (state->managedQuotaDay == day && state->managedQuotaDay != 0) {
            return;
        }
        bool changed = false;
        OME::State::Mutate(a_actorID,
            [a_now, &changed](OME::State::ActorState& a_state) {
                changed = true;
                RollQuotaDay(a_state, a_now);
            });
        if (changed) {
            if (auto* actor =
                    RE::TESForm::LookupByID<RE::Actor>(a_actorID)) {
                OME::Factions::SyncCut(actor);
            }
        }
    }

    int CycleQuota(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0;
        }
        if (!a_actor) {
            return 0;
        }
        const auto id = a_actor->GetFormID();
        const auto now = OME::State::CurrentGameTime();
        int nextQuota = 0;
        OME::State::Mutate(id, [now, &nextQuota](OME::State::ActorState& a_state) {
            if (!a_state.managedByPlayer) {
                return;
            }
            RollQuotaDay(a_state, now);
            auto index = std::size_t{ 0 };
            for (std::size_t i = 0; i < kQuotaChoices.size(); ++i) {
                if (kQuotaChoices[i] == a_state.managedQuotaLiters) {
                    index = i;
                    break;
                }
            }
            index = (index + 1) % kQuotaChoices.size();
            a_state.managedQuotaLiters = kQuotaChoices[index];
            a_state.managedQuotaSold = 0.0;
            a_state.managedQuotaDay = static_cast<int>(now / 24.0) + 1;
            nextQuota = a_state.managedQuotaLiters;
        });
        return nextQuota;
    }

    std::uint8_t CycleContract(std::uint32_t a_formID)
    {
        if (!OME::Features::SecondaryEnabled() || a_formID == 0) {
            return 0;
        }
        std::uint8_t next = 0;
        OME::State::Mutate(a_formID,
            [&next](OME::State::ActorState& a_state) {
                if (!a_state.managedByPlayer) {
                    return;
                }
                a_state.managedContractType =
                    a_state.managedContractType == 0 ? 1 : 0;
                const double base =
                    a_state.managedContractType == 1 ?
                        kSlaveryRefusalChance :
                        kStandardRefusalChance;
                a_state.managedRefusalChance = (std::max)(
                    a_state.managedRefusalChance, base);
                a_state.managedRefusalChance = (std::min)(
                    a_state.managedRefusalChance, kMaxRefusalChance);
                next = a_state.managedContractType;
            });
        return next;
    }

    std::uint8_t CycleContract(RE::Actor* a_actor)
    {
        return a_actor ? CycleContract(a_actor->GetFormID()) : 0;
    }

    ContractKind CycleContractKind(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() || !a_actor) {
            return ContractKind::None;
        }
        const auto id = a_actor->GetFormID();
        const auto now = OME::State::CurrentGameTime();
        ContractKind next = ContractKind::None;
        OME::State::Mutate(id, [now, &next](OME::State::ActorState& a_state) {
            if (!a_state.managedByPlayer) {
                return;
            }
            ContractKind kind = static_cast<ContractKind>(
                a_state.managedContractKind);
            switch (kind) {
            case ContractKind::None:
                kind = ContractKind::Supply;
                break;
            case ContractKind::Supply:
                kind = ContractKind::Quality;
                break;
            case ContractKind::Quality:
                kind = ContractKind::Market;
                break;
            default:
                kind = ContractKind::None;
                break;
            }
            configureContract(a_state, kind, now);
            next = kind;
        });
        return next;
    }

    void OnSale(std::uint32_t a_actorID, double a_liters, int a_gold,
        std::uint32_t a_qualityTier)
    {
        if (!OME::Features::SecondaryEnabled() || a_actorID == 0) {
            return;
        }
        OME::State::Mutate(a_actorID,
            [a_liters, a_gold, a_qualityTier](OME::State::ActorState& a_state) {
                if (!a_state.managedByPlayer ||
                    a_state.managedContractKind == 0) {
                    return;
                }
                switch (static_cast<ContractKind>(
                    a_state.managedContractKind)) {
                case ContractKind::Supply:
                    a_state.managedContractProgress +=
                        (std::max)(0.0, a_liters);
                    break;
                case ContractKind::Quality:
                    if (a_qualityTier >= 3) {
                        a_state.managedContractProgress += 1.0;
                    }
                    break;
                case ContractKind::Market:
                    a_state.managedContractProgress +=
                        static_cast<double>((std::max)(0, a_gold));
                    break;
                default:
                    break;
                }
            });
    }

    double ContractShareBonus(const State::ActorState& a_state)
    {
        return a_state.managedByPlayer && a_state.managedContractType == 1 ?
                   kSlaveryShareBonus :
                   0.0;
    }

    Role CycleRole(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() || !a_actor) {
            return Role::None;
        }
        auto result = Role::None;
        OME::State::Mutate(a_actor->GetFormID(),
            [&result](OME::State::ActorState& a_state) {
                if (!a_state.managedByPlayer) {
                    return;
                }
                a_state.managedRole =
                    static_cast<std::uint8_t>((a_state.managedRole + 1) % 4);
                switch (a_state.managedRole) {
                case 1:
                    result = Role::Dairy;
                    break;
                case 2:
                    result = Role::Quality;
                    break;
                case 3:
                    result = Role::Market;
                    break;
                default:
                    result = Role::None;
                    break;
                }
            });
        return result;
    }

    void Release(std::uint32_t a_formID)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return;
        }
        if (a_formID == 0) {
            return;
        }
        OME::State::Mutate(a_formID,
            [](OME::State::ActorState& a_state) {
                a_state.managedByPlayer = false;
                a_state.managedRole = 0;
                a_state.managedLocation.clear();
                a_state.managedPendingGold = 0.0;
                a_state.managedSince = 0.0;
                a_state.managedLastCollected = 0.0;
                a_state.managedRefusedUntil = 0.0;
                a_state.managedQuotaLiters = 0;
                a_state.managedQuotaSold = 0.0;
                a_state.managedQuotaDay = 0;
                a_state.managedContractType = 0;
                a_state.managedContractKind = 0;
                a_state.managedContractTarget = 0.0;
                a_state.managedContractProgress = 0.0;
                a_state.managedContractDeadline = 0.0;
                a_state.managedContractReward = 0;
                a_state.managedContractRenewals = 0;
                a_state.managedRefusalChance = 0.0;
                a_state.managedCutTalkUntil = 0.0;
                a_state.managedWorkTalkUntil = 0.0;
            });
        if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_formID)) {
            OME::Factions::SetManaged(actor, false);
            OME::Factions::SetPaymentRefused(actor, false);
            OME::Factions::SyncCut(actor);
            OME::NpcTree::AutoAllocate(actor);
        }
        SKSE::log::info("OME: management released {:08X}", a_formID);
    }

    bool CureMilkMaid(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        const auto current = OME::State::Find(a_actor->GetFormID());
        if (!current || !current->isMilkMaid) {
            return false;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        int pendingGold = 0;
        // A cured maid must not be re-added by the initial-roll or rule path
        // on the next SyncActor. Clear both markers before syncing factions.
        OME::State::SetMilkMaidRoll(a_actor->GetFormID(), false);
        OME::State::RemoveMilkMaidRule(a_actor->GetFormID());
        if (auto* base = a_actor->GetActorBase()) {
            OME::State::RemoveMilkMaidRule(base->GetFormID());
        }
        OME::State::Mutate(a_actor->GetFormID(),
            [&](OME::State::ActorState& a_state) {
                if (a_state.managedByPlayer &&
                    a_state.managedPendingGold > 0.0) {
                    pendingGold = static_cast<int>(
                        std::floor(a_state.managedPendingGold));
                }
                // The bond ends, but lifetime totals, traits, bloodline/NPC
                // trees, vendor skill/morale and cooldowns remain.
                a_state.isMilkMaid = false;
                a_state.milkMaidSource = 0;
                a_state.managedByPlayer = false;
                a_state.managedRole = 0;
                a_state.managedLocation.clear();
                a_state.managedPendingGold = 0.0;
                a_state.managedSince = 0.0;
                a_state.managedLastCollected = 0.0;
                a_state.managedRefusedUntil = 0.0;
                a_state.managedQuotaLiters = 0;
                a_state.managedQuotaSold = 0.0;
                a_state.managedQuotaDay = 0;
                a_state.managedContractType = 0;
                a_state.managedContractKind = 0;
                a_state.managedContractTarget = 0.0;
                a_state.managedContractProgress = 0.0;
                a_state.managedContractDeadline = 0.0;
                a_state.managedContractReward = 0;
                a_state.managedContractRenewals = 0;
                a_state.managedRefusalChance = 0.0;
                a_state.managedCutTalkUntil = 0.0;
                a_state.managedWorkTalkUntil = 0.0;
            });

        if (pendingGold > 0 && player && a_actor != player) {
            if (auto* gold = GoldForm()) {
                player->AddObjectToContainer(gold, nullptr, pendingGold, nullptr);
                Notify(std::format("Contract settled: {} gold.", pendingGold));
            }
        }

        OME::Factions::SetPaymentRefused(a_actor, false);
        OME::Factions::SyncActor(a_actor);
        OME::Factions::SyncCut(a_actor);
        const char* name = a_actor->GetDisplayFullName();
        Notify(std::format("{}: {}", name && *name ? name : "Milk Maid",
            OME::Locale::Get("cure.milkmaid")));
        SKSE::log::info("OME: cured Milk Maid {:08X}", a_actor->GetFormID());
        return true;
    }

    void Release(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return;
        }
        if (a_actor) {
            Release(a_actor->GetFormID());
        }
    }

    std::atomic<bool>  g_managePending{ false };
    RE::FormID         g_manageActorID{ 0 };
    std::uint8_t       g_manageAction{ 0 };  // 0 assign, 1 collect

    void ManageMessageCallback(std::uint8_t a_button)
    {
        const auto actorID = g_manageActorID;
        const auto action = g_manageAction;
        g_managePending.store(false, std::memory_order_release);
        g_manageActorID = 0;

        auto* form = actorID != 0 ? RE::TESForm::LookupByID(actorID) : nullptr;
        auto* actor = form ? form->As<RE::Actor>() : nullptr;
        if (!actor || a_button != 0) {
            return;
        }
        const auto state = OME::State::Find(actor->GetFormID());
        if (!state || !state->managedByPlayer) {
            return;
        }
        const auto name = DisplayName(actor);
        if (action == 0) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            const auto location = IsFollower(actor) && player ?
                                      LocationName(player) :
                                      LocationName(actor);
            if (Assign(actor, location)) {
                Notify(std::format("{} is now working in {}.", name, location));
            } else {
                Notify("She cannot be assigned right now.");
            }
            return;
        }
        const auto outcome = TryCollect(actor);
        if (outcome.result == CollectResult::Paid) {
            Notify(std::format(
                "Collected {} gold from {} ({}, milk {:.0f}%).", outcome.gold,
                name, state->managedLocation, MilkPercent(actor)));
        } else if (outcome.result == CollectResult::Refused) {
            return;
        } else {
            Notify(std::format(
                "{} has no earnings yet ({}, milk {:.0f}%).", name,
                state->managedLocation, MilkPercent(actor)));
        }
    }

    [[nodiscard]] bool CreateManageBox(const std::string& a_text,
        const std::array<std::string, 2>& a_buttons, int a_buttonCount)
    {
        constexpr auto warning = RE::WARNING_TYPES::kInGameMessage;
        constexpr auto depth = RE::UI_DEPTH_PRIORITY::kMessage;
        auto* callback = &ManageMessageCallback;
        switch (a_buttonCount) {
        case 1:
            return RE::MessageBoxMenu::Create(a_text.c_str(), callback, 0,
                warning, depth, a_buttons[0].c_str());
        case 2:
            return RE::MessageBoxMenu::Create(a_text.c_str(), callback, 0,
                warning, depth, a_buttons[0].c_str(), a_buttons[1].c_str());
        default:
            return false;
        }
    }

    [[nodiscard]] bool OpenManageMenu(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        if (g_managePending.exchange(true, std::memory_order_acq_rel)) {
            return true;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state || !state->managedByPlayer) {
            g_managePending.store(false, std::memory_order_release);
            return false;
        }

        std::array<std::string, 2> buttons;
        int optionCount = 0;
        if (state->managedLocation.empty()) {
            buttons[optionCount++] = "Assign her to work here.";
            g_manageAction = 0;
        } else {
            buttons[optionCount++] = "Collect earnings.";
            g_manageAction = 1;
        }
        buttons[optionCount++] = "Not now.";

        const auto name = DisplayName(a_actor);
        const auto text = std::format("What do you need from {}?", name);
        g_manageActorID = a_actor->GetFormID();
        if (!CreateManageBox(text, buttons, optionCount)) {
            g_managePending.store(false, std::memory_order_release);
            g_manageActorID = 0;
            return false;
        }
        return true;
    }

    bool RecruitMilkMaid(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled() ||
            !IsValidManagedTarget(a_actor)) {
            return false;
        }
        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state || !state->isMilkMaid) {
            Notify("She must be a Milk Maid first.");
            return false;
        }
        if (state->managedByPlayer) {
            Notify("She already works for you.");
            return false;
        }

        const auto now = OME::State::CurrentGameTime();
        const auto name = DisplayName(a_actor);
        if (now < state->managedRefusedUntil) {
            Notify(std::format(
                "{} is still upset about the last refusal.", name));
            return false;
        }

        const int recruitDc = state->deceivedConversion ? 50 : 75;
        const int recruitFallback = state->deceivedConversion ? 80 : 60;
        if (!SkillCheck(
                static_cast<int>(OME::VanillaSkills::Skill::Speech),
                recruitDc, recruitFallback)) {
            MarkRefused(a_actor->GetFormID(), now);
            Notify(std::format(
                "{} (milk {:.0f}%) refuses to work for you.", name,
                MilkPercent(a_actor)));
            return false;
        }
        if (!Recruit(a_actor)) {
            Notify("She cannot be recruited right now.");
            return false;
        }
        Notify(std::format(
            "{} (milk {:.0f}%) agrees to work for you{}. Talk again to assign her.",
            name, MilkPercent(a_actor),
            state->deceivedConversion ? ", still off balance from the trick" : ""));
        return true;
    }

    void Interact(RE::Actor* a_actor)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return;
        }
        if (!IsValidManagedTarget(a_actor)) {
            return;
        }

        // The alternate shock INFO has just shown her surprised line. Consume
        // the one-shot marker and let the normal Manage INFO return next time.
        if (OME::Factions::IsDeceived(a_actor)) {
            OME::Factions::ClearDeceived(a_actor);
            return;
        }

        const auto state = OME::State::Find(a_actor->GetFormID());
        if (!state || !state->isMilkMaid) {
            Notify("She must be a Milk Maid first.");
            return;
        }
        if (!state->managedByPlayer) {
            Notify("She isn't working for you yet.");
            return;
        }
        (void)OpenManageMenu(a_actor);
    }
}





