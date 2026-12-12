// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Bloodline.h"

#include "OME/BloodlineNodes.h"
#include "OME/Config.h"
#include "OME/Factions.h"
#include "OME/Features.h"
#include "OME/Locale.h"
#include "OME/Magelight.h"
#include "OME/Quality.h"
#include "OME/State.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>
#include <RE/B/BGSKeyword.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESFaction.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESGlobal.h>
#include <RE/T/TESRace.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <initializer_list>
#include <string>
#include <string_view>

namespace
{
    constexpr RE::FormID kVampireKeyword{ 0x000A82BB };
    constexpr RE::FormID kWerewolfRace{ 0x000CDD84 };
    constexpr RE::FormID kPlayerWerewolfFaction{ 0x00091822 };
    constexpr RE::FormID kWerewolfFaction{ 0x00043594 };
    constexpr RE::FormID kPlayerIsWerewolf{ 0x000ED06C };

    [[nodiscard]] bool contains(std::string_view a_text, std::string_view a_needle)
    {
        return a_text.find(a_needle) != std::string_view::npos;
    }

    [[nodiscard]] bool isPlayer(const RE::Actor* a_actor)
    {
        return a_actor && a_actor == RE::PlayerCharacter::GetSingleton();
    }

    [[nodiscard]] RE::TESRace* raceOf(RE::Actor* a_actor)
    {
        return a_actor ? a_actor->GetRace() : nullptr;
    }

    [[nodiscard]] bool raceIdIs(RE::TESRace* a_race, RE::FormID a_formID)
    {
        return a_race && a_race->GetFormID() == a_formID;
    }

    [[nodiscard]] bool raceNameContains(RE::TESRace* a_race, std::string_view a_needle)
    {
        if (!a_race) {
            return false;
        }
        const char* editorID = a_race->GetFormEditorID();
        if (!editorID) {
            return false;
        }
        return contains(editorID, a_needle);
    }

    constexpr auto& kNodes = OME::Bloodline::Data::Nodes;

    [[nodiscard]] std::string nodeSlug(std::string_view a_name)
    {
        std::string slug;
        slug.reserve(a_name.size());
        for (const unsigned char c : a_name) {
            if (std::isalnum(c) != 0) {
                slug.push_back(static_cast<char>(std::tolower(c)));
            } else if (!slug.empty() && slug.back() != '_') {
                slug.push_back('_');
            }
        }
        while (!slug.empty() && slug.back() == '_') {
            slug.pop_back();
        }
        return slug;
    }

    [[nodiscard]] std::string localized(std::string_view a_key,
        std::string_view a_fallback)
    {
        const auto value = OME::Locale::Get(a_key);
        return value.empty() || value == std::string(a_key) ?
                   std::string(a_fallback) :
                   value;
    }

    [[nodiscard]] std::string formatTemplate(std::string a_template,
        std::initializer_list<std::string> a_args)
    {
        std::size_t index = 0;
        for (const auto& arg : a_args) {
            const auto token = std::format("{{{}}}", index++);
            std::size_t position = 0;
            while ((position = a_template.find(token, position)) !=
                   std::string::npos) {
                a_template.replace(position, token.size(), arg);
                position += arg.size();
            }
        }
        return a_template;
    }

    [[nodiscard]] bool sexAllows(OME::Bloodline::PlayerSex a_player,
        OME::Bloodline::NodeSex a_node)
    {
        if (a_player == OME::Bloodline::PlayerSex::Futa) {
            return true;
        }
        return (a_player == OME::Bloodline::PlayerSex::Male) ==
               (a_node == OME::Bloodline::NodeSex::Male);
    }

    [[nodiscard]] constexpr int rankSlot(int a_slot)
    {
        return (std::clamp)(a_slot, 0, 20) * 3;
    }

    [[nodiscard]] constexpr int rankOfRaw(std::uint64_t a_ranks, int a_slot)
    {
        if (a_slot < 0 || a_slot >= OME::Bloodline::kRankedSlots) {
            return 0;
        }
        return static_cast<int>((a_ranks >> rankSlot(a_slot)) & 0x7u);
    }

    // Node costs are identical across paths; this lets refunds use slot bits
    // without knowing which path the mask was earned on.
    constexpr std::array<int, 28> kSlotCost{ {
        1, 1, 2, 2, 2, 3, 1, 2, 2, 2, 3, 1, 2, 2, 2, 3,
        1, 2, 2, 2, 3, 2, 2, 3, 3, 3, 3, 3
    } };

    [[nodiscard]] std::uint64_t ranksFromMask(std::uint32_t a_mask,
        OME::Bloodline::NodeSex)
    {
        std::uint64_t ranks = 0;
        for (int slot = 0; slot < OME::Bloodline::kRankedSlots; ++slot) {
            if ((a_mask & (1u << slot)) != 0) {
                ranks |= std::uint64_t{ 1 } << rankSlot(slot);
            }
        }
        return ranks;
    }

    [[nodiscard]] int spentPoints(std::uint32_t a_mask,
        OME::Bloodline::NodeSex)
    {
        int total = 0;
        for (int slot = 0; slot < OME::Bloodline::kSlotsPerTree; ++slot) {
            if ((a_mask & (1u << slot)) != 0) {
                total += kSlotCost[slot];
            }
        }
        return total;
    }

    void ensureEarned(OME::State::ActorState& a_state)
    {
        if (a_state.bloodlineEarned == 0 &&
            (a_state.bloodlinePoints > 0 || a_state.bloodlineNodes != 0)) {
            a_state.bloodlineEarned = (std::clamp)(
                a_state.bloodlinePoints +
                    spentPoints(a_state.bloodlineNodes,
                        OME::Bloodline::NodeSex::Female),
                0, 9999);
        }
        if (a_state.bloodlineSemenEarned == 0 &&
            (a_state.bloodlineSemenPoints > 0 ||
                a_state.bloodlineMaleNodes != 0)) {
            a_state.bloodlineSemenEarned = (std::clamp)(
                a_state.bloodlineSemenPoints +
                    spentPoints(a_state.bloodlineMaleNodes,
                        OME::Bloodline::NodeSex::Male),
                0, 9999);
        }
    }

    constexpr int kPointsCap = 9999;

    // Refunds every unlocked node and clears the whole tree for that sex.
    // Masks use local slot bits, so a path change cannot leave another path's
    // nodes behind: the old tree is fully refunded before the new path starts.
    // Points return to the matching fluid pool so a bloodline change never
    // loses earned progress. Costs are path-independent.
    int refundAndClear(OME::State::ActorState& a_state,
        OME::Bloodline::NodeSex a_sex)
    {
        auto& mask = a_sex == OME::Bloodline::NodeSex::Male ?
                         a_state.bloodlineMaleNodes :
                         a_state.bloodlineNodes;
        auto& ranks = a_sex == OME::Bloodline::NodeSex::Male ?
                          a_state.bloodlineMaleRanks :
                          a_state.bloodlineRanks;
        auto& points = a_sex == OME::Bloodline::NodeSex::Male ?
                           a_state.bloodlineSemenPoints :
                           a_state.bloodlinePoints;
        if (ranks == 0 && mask != 0) {
            ranks = ranksFromMask(mask, a_sex);
        }

        int refund = 0;
        for (int slot = 0; slot < OME::Bloodline::kSlotsPerTree; ++slot) {
            if ((mask & (1u << slot)) == 0) {
                continue;
            }
            const int rank = rankOfRaw(ranks, slot);
            refund += kSlotCost[slot] + (std::max)(0, rank - 1);
        }
        mask = 0;
        ranks = 0;
        points = (std::min)(kPointsCap, points + refund);
        return refund;
    }

    [[nodiscard]] double nextCost(double a_base, int a_earned)
    {
        const auto& cfg = OME::Config::Get().bloodline;
        const double growth = 1.0 + cfg.growthPercent / 100.0;
        const double cost = a_base * std::pow(growth,
            static_cast<double>((std::max)(0, a_earned)));
        return (std::clamp)(cost, 0.1, 1000000.0);
    }

    [[nodiscard]] double pointValue(
        const OME::State::ActorState& a_state, bool a_semen)
    {
        const auto info = a_semen ?
                              OME::Quality::ForSemen(a_state) :
                              OME::Quality::ForMilk(a_state);
        const auto& cfg = OME::Config::Get().bloodline;
        double value = 1.0 + cfg.qualityWeight * (info.multiplier - 1.0);
        value = (std::max)(0.1, value);
        if (info.tier == OME::Quality::Tier::Perfect) {
            value *= cfg.denseMultiplier;
        }
        return value;
    }
}

namespace OME::Bloodline
{
    std::span<const NodeInfo> Nodes()
    {
        return kNodes;
    }

    std::uint64_t TraitForNode(const NodeInfo& a_node)
    {
        // One fork per branch also grants an innate trait at rank 1. The
        // other fork keeps the pure stat path; the capstone still grants its
        // passive trait at max rank.
        switch (a_node.slot) {
        case 4:
            return Traits::kAbundant;
        case 9:
            return Traits::kPrized;
        case 14:
            return Traits::kRenowned;
        case 19:
            return Traits::kFreeflow;
        case 21:
            return Traits::kVolatile;
        case 22:
            return Traits::kLacadict;
        case 23:
            return Traits::kNotorious;
        case 24:
            return Traits::kMilkbound;
        case 25:
            return Traits::kSweet;
        case 26:
            return Traits::kSilverTongue;
        case 27:
            return Traits::kEnduring;
        default:
            return Traits::kNone;
        }
    }

    bool IsVampire(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        if (auto* keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(kVampireKeyword);
            keyword && (a_actor->HasKeyword(keyword) ||
                           (a_actor->GetActorBase() &&
                               a_actor->GetActorBase()->HasKeyword(keyword)))) {
            return true;
        }

        auto* race = raceOf(a_actor);
        if (!race) {
            return false;
        }
        switch (race->GetFormID()) {
        case 0x00088794:  // NordRaceVampire
        case 0x0008883A:  // ArgonianRaceVampire
        case 0x0008883C:  // BretonRaceVampire
        case 0x0008883D:  // DarkElfRaceVampire
        case 0x00088840:  // HighElfRaceVampire
        case 0x00088844:  // ImperialRaceVampire
        case 0x00088845:  // KhajiitRaceVampire
        case 0x00088846:  // RedguardRaceVampire
        case 0x00088884:  // WoodElfRaceVampire
        case 0x000A82B9:  // OrcRaceVampire
        case 0x000A82BA:  // ElderRaceVampire
        case 0x00108272:  // BretonRaceChildVampire
            return true;
        default:
            break;
        }
        return raceNameContains(race, "Vampire");
    }

    bool IsWerewolf(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return false;
        }
        if (raceIdIs(raceOf(a_actor), kWerewolfRace)) {
            return true;
        }
        if (auto* faction = RE::TESForm::LookupByID<RE::TESFaction>(kWerewolfFaction);
            faction && a_actor->GetFactionRank(faction, false) >= 0) {
            return true;
        }
        if (!isPlayer(a_actor)) {
            return false;
        }
        if (auto* global = RE::TESForm::LookupByID<RE::TESGlobal>(kPlayerIsWerewolf);
            global && global->value != 0.0f) {
            return true;
        }
        if (auto* faction = RE::TESForm::LookupByID<RE::TESFaction>(kPlayerWerewolfFaction);
            faction && (a_actor->GetFactionRank(faction, true) >= 0 ||
                           a_actor->GetFactionRank(faction, false) >= 0)) {
            return true;
        }
        return false;
    }

    Kind DetectKind(RE::Actor* a_actor)
    {
        if (IsWerewolf(a_actor)) {
            return Kind::Werewolf;
        }
        if (IsVampire(a_actor)) {
            return Kind::Vampire;
        }
        return Kind::Mortal;
    }

    Race DetectRace(RE::Actor* a_actor)
    {
        auto* race = raceOf(a_actor);
        if (!race) {
            return Race::None;
        }
        switch (race->GetFormID()) {
        case 0x00013746:  // NordRace
        case 0x00088794:  // NordRaceVampire
            return Race::Nord;
        case 0x00013744:  // ImperialRace
        case 0x00088844:  // ImperialRaceVampire
            return Race::Imperial;
        case 0x00013741:  // BretonRace
        case 0x0008883C:  // BretonRaceVampire
        case 0x00108272:  // BretonRaceChildVampire
            return Race::Breton;
        case 0x00013748:  // RedguardRace
        case 0x00088846:  // RedguardRaceVampire
            return Race::Redguard;
        case 0x00013743:  // HighElfRace
        case 0x00088840:  // HighElfRaceVampire
            return Race::Altmer;
        case 0x00013749:  // WoodElfRace
        case 0x00088884:  // WoodElfRaceVampire
            return Race::Bosmer;
        case 0x00013742:  // DarkElfRace
        case 0x0008883D:  // DarkElfRaceVampire
            return Race::Dunmer;
        case 0x00013747:  // OrcRace
        case 0x000A82B9:  // OrcRaceVampire
            return Race::Orsimer;
        case 0x00013745:  // KhajiitRace
        case 0x00088845:  // KhajiitRaceVampire
            return Race::Khajiit;
        case 0x00013740:  // ArgonianRace
        case 0x0008883A:  // ArgonianRaceVampire
            return Race::Argonian;
        default:
            break;
        }

        if (raceNameContains(race, "Khajiit")) {
            return Race::Khajiit;
        }
        if (raceNameContains(race, "Argonian")) {
            return Race::Argonian;
        }
        if (raceNameContains(race, "Nord")) {
            return Race::Nord;
        }
        if (raceNameContains(race, "Imperial")) {
            return Race::Imperial;
        }
        if (raceNameContains(race, "Breton")) {
            return Race::Breton;
        }
        if (raceNameContains(race, "Redguard")) {
            return Race::Redguard;
        }
        if (raceNameContains(race, "HighElf") || raceNameContains(race, "Altmer")) {
            return Race::Altmer;
        }
        if (raceNameContains(race, "WoodElf") || raceNameContains(race, "Bosmer")) {
            return Race::Bosmer;
        }
        if (raceNameContains(race, "DarkElf") || raceNameContains(race, "Dunmer")) {
            return Race::Dunmer;
        }
        if (raceNameContains(race, "Orc") ||
            raceNameContains(race, "Orsimer")) {
            return Race::Orsimer;
        }
        return Race::None;
    }

    PlayerSex DetectSex(RE::Actor* a_actor)
    {
        if (!a_actor) {
            return PlayerSex::Female;
        }
        if (Factions::IsMale(a_actor)) {
            return PlayerSex::Male;
        }
        if (Factions::IsFuta(a_actor)) {
            return PlayerSex::Futa;
        }
        return PlayerSex::Female;
    }

    const char* KindName(Kind a_kind)
    {
        switch (a_kind) {
        case Kind::Vampire:
            return "Vampire";
        case Kind::Werewolf:
            return "Werewolf";
        default:
            return "Mortal";
        }
    }

    const char* SexName(PlayerSex a_sex)
    {
        switch (a_sex) {
        case PlayerSex::Male:
            return "Male";
        case PlayerSex::Futa:
            return "Futa";
        default:
            return "Female";
        }
    }

    std::string NodeName(const NodeInfo& a_node)
    {
        const auto slug = nodeSlug(a_node.name ? a_node.name : "");
        const auto key = "bloodline.node." + slug + ".name";
        return localized(key, a_node.name ? a_node.name : "");
    }

    std::string NodeEffectText(const NodeInfo& a_node, int a_rank)
    {
        if (a_rank <= 0) {
            return localized("bloodline.effect.none", "Not learned");
        }
        const bool male = a_node.sex == NodeSex::Male;
        const auto fluid = male ?
                               localized("bloodline.fluid.semen", "semen") :
                               localized("bloodline.fluid.milk", "milk");
        std::string out;
        const auto append = [&out](std::string a_text) {
            if (!out.empty()) {
                out += " \xC2\xB7 ";
            }
            out += std::move(a_text);
        };
        if (a_node.productionPerRank != 0.0f) {
            const auto value = std::format("{:+.1f}",
                a_node.productionPerRank * a_rank * 100.0f);
            append(formatTemplate(
                localized("bloodline.effect.production",
                    "{0}% {1} production"),
                { value, fluid }));
        }
        if (a_node.qualityPerRank != 0.0f) {
            const auto value = std::format("{:+.1f}",
                a_node.qualityPerRank * a_rank * 100.0f);
            append(formatTemplate(
                localized(male ? "bloodline.effect.qualityPotency" :
                                 "bloodline.effect.quality",
                    male ? "{0}% {1} quality/potency" :
                           "{0}% {1} quality"),
                { value, fluid }));
        }
        if (a_node.sharePerRank != 0.0f) {
            const auto value = std::format("{:+.0f}",
                a_node.sharePerRank * a_rank * 100.0f);
            append(formatTemplate(
                localized("bloodline.effect.share", "{0} pp sale share"),
                { value }));
        }
        switch (a_node.passive) {
        case Passive::Overflow:
            if (a_rank >= a_node.maxRank) {
                append(localized("bloodline.effect.overflowMax",
                    "Ignores fullness slowdown completely"));
            } else {
                const auto value = std::format("{:.0f}",
                    a_node.passivePerRank * a_rank * 100.0f);
                append(formatTemplate(
                    localized("bloodline.effect.overflow",
                        "Reduces fullness slowdown by {0}%"),
                    { value }));
            }
            break;
        case Passive::DenseChance:
            if (a_rank >= a_node.maxRank) {
                append(localized("bloodline.effect.denseMax",
                    "Every extraction is Perfect/dense"));
            } else {
                const auto value = std::format("{:.0f}",
                    a_node.passivePerRank * a_rank);
                append(formatTemplate(
                    localized("bloodline.effect.dense",
                        "+{0} percentage points of dense chance"),
                    { value }));
            }
            break;
        case Passive::MerchantFavor:
            if (a_rank >= a_node.maxRank) {
                append(localized("bloodline.effect.favorMax",
                    "Sales are guaranteed"));
            } else {
                const auto value = std::format("{:.0f}",
                    a_node.passivePerRank * a_rank);
                append(formatTemplate(
                    localized("bloodline.effect.favor",
                        "+{0}% guaranteed sale chance"),
                    { value }));
            }
            break;
        case Passive::Extraction:
            {
                const auto value = std::format("{:.0f}",
                    a_node.passivePerRank * a_rank * 100.0f);
                append(formatTemplate(
                    localized("bloodline.effect.extraction",
                        "+{0}% extraction speed"),
                    { value }));
            }
            break;
        default:
            break;
        }
        if (a_rank > 0) {
            if (const auto trait = TraitForNode(a_node)) {
                for (const auto& info : Traits::All()) {
                    if (info.bit == trait) {
                        append(formatTemplate(
                            localized("bloodline.effect.trait",
                                "Grants trait: {0}"),
                            { info.name }));
                        break;
                    }
                }
            }
        }
        return out.empty() ? localized("bloodline.effect.none", "Not learned") :
                             out;
    }

    std::string NodeDescription(const NodeInfo& a_node)
    {
        return formatTemplate(
            localized("bloodline.effect.perRank", "Per rank: {0}"),
            { NodeEffectText(a_node, 1) });
    }

    std::string KindLabel(Kind a_kind)
    {
        const auto fallback = KindName(a_kind);
        switch (a_kind) {
        case Kind::Vampire:
            return localized("bloodline.kind.vampire", fallback);
        case Kind::Werewolf:
            return localized("bloodline.kind.werewolf", fallback);
        default:
            return localized("bloodline.kind.mortal", fallback);
        }
    }

    std::string SexLabel(PlayerSex a_sex)
    {
        const auto fallback = SexName(a_sex);
        switch (a_sex) {
        case PlayerSex::Male:
            return localized("bloodline.sex.male", fallback);
        case PlayerSex::Futa:
            return localized("bloodline.sex.futa", fallback);
        default:
            return localized("bloodline.sex.female", fallback);
        }
    }

    std::string SkillLabel(std::string_view a_skillName)
    {
        const auto slug = nodeSlug(a_skillName);
        return localized("bloodline.skill." + slug, a_skillName);
    }

    std::string BranchLabel(Branch a_branch)
    {
        switch (a_branch) {
        case Branch::Yield:
            return localized("bloodline.branch.yield", "Yield");
        case Branch::Quality:
            return localized("bloodline.branch.quality", "Quality");
        case Branch::Commerce:
            return localized("bloodline.branch.commerce", "Commerce");
        case Branch::Extraction:
            return localized("bloodline.branch.extraction", "Extraction");
        case Branch::Forbidden:
            return localized("bloodline.branch.forbidden", "Forbidden");
        default:
            return localized("bloodline.branch.root", "Root");
        }
    }

    std::string PassiveLabel(Passive a_passive)
    {
        switch (a_passive) {
        case Passive::Overflow:
            return localized("bloodline.passive.overflow", "Overflow");
        case Passive::DenseChance:
            return localized("bloodline.passive.dense", "Dense Promise");
        case Passive::MerchantFavor:
            return localized("bloodline.passive.favor", "Merchant's Favor");
        case Passive::Extraction:
            return localized("bloodline.passive.extraction", "Master Extraction");
        default:
            return {};
        }
    }

    const char* RaceName(Race a_race)
    {
        switch (a_race) {
        case Race::Nord:
            return "Nord";
        case Race::Imperial:
            return "Imperial";
        case Race::Breton:
            return "Breton";
        case Race::Redguard:
            return "Redguard";
        case Race::Altmer:
            return "Altmer";
        case Race::Bosmer:
            return "Bosmer";
        case Race::Dunmer:
            return "Dunmer";
        case Race::Orsimer:
            return "Orsimer";
        case Race::Khajiit:
            return "Khajiit";
        case Race::Argonian:
            return "Argonian";
        default:
            return "Unknown";
        }
    }

    void SyncPlayer(RE::Actor* a_actor)
    {
        if (!a_actor || !isPlayer(a_actor) || !a_actor->GetParentCell() ||
            !a_actor->Is3DLoaded()) {
            return;
        }
        const auto actorID = a_actor->GetFormID();
        if (!Features::SecondaryEnabled()) {
            // Core-only install: no permanent vanilla skill modifiers are
            // applied anymore; the tree is level-based and self-contained.
            return;
        }
        const auto path = static_cast<std::uint8_t>(DetectKind(a_actor));
        auto info = State::InspectBloodline(actorID);

        // v0.1 saves only stored the unlocked mask. Seed rank 1 for those
        // nodes so the old +5 skill bonuses map to the new level system.
        if (info.exists &&
            ((info.nodes != 0 && info.ranks == 0) ||
                (info.maleNodes != 0 && info.maleRanks == 0))) {
            State::Mutate(actorID, [](State::ActorState& a_state) {
                if (a_state.bloodlineRanks == 0 &&
                    a_state.bloodlineNodes != 0) {
                    a_state.bloodlineRanks = ranksFromMask(
                        a_state.bloodlineNodes, NodeSex::Female);
                }
                if (a_state.bloodlineMaleRanks == 0 &&
                    a_state.bloodlineMaleNodes != 0) {
                    a_state.bloodlineMaleRanks = ranksFromMask(
                        a_state.bloodlineMaleNodes, NodeSex::Male);
                }
            });
            info = State::InspectBloodline(actorID);
        }

        // Saved permanent modifiers are already in the actor values. No
        // vanilla skill buffs are applied by the level-based tree.
        if (!info.exists || info.path != path) {
            int refundFemale = 0;
            int refundMale = 0;
            State::Mutate(actorID, [&](State::ActorState& a_state) {
                // The old path's nodes are all in the local slot mask, so the
                // whole tree can be refunded without guessing which path it
                // came from. This also cleans states whose path was updated
                // elsewhere before the refund ran.
                refundFemale = refundAndClear(a_state, NodeSex::Female);
                refundMale = refundAndClear(a_state, NodeSex::Male);
                a_state.bloodlinePath = path;
            });
            if (refundFemale != 0 || refundMale != 0) {
                SKSE::log::info(
                    "OME bloodline: sync refunded {} milk and {} seed points",
                    refundFemale, refundMale);
            }
            info = State::InspectBloodline(actorID);
        }

        if (info.exists && info.path == path) {
            return;
        }
    }

    double FutaExperienceMultiplier()
    {
        const auto production = Config::Get().production.futaProductionMultiplier;
        return 1.0 / (std::clamp)(production, 0.05, 10.0);
    }

    void OnPlayerMilkExtracted(double a_liters)
    {
        if (!Features::SecondaryEnabled() || a_liters <= 0.0) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        if (Factions::IsFuta(player)) {
            a_liters *= FutaExperienceMultiplier();
        }
        State::Mutate(player->GetFormID(), [a_liters](State::ActorState& a_state) {
            ensureEarned(a_state);
            a_state.bloodlineProgress += a_liters * pointValue(a_state, false);
            for (int guard = 0; guard < 1000; ++guard) {
                const double cost = nextCost(
                    Config::Get().bloodline.milkBaseLiters,
                    a_state.bloodlineEarned);
                if (a_state.bloodlineProgress < cost) {
                    break;
                }
                a_state.bloodlineProgress -= cost;
                a_state.bloodlinePoints = (std::min)(kPointsCap,
                    a_state.bloodlinePoints + 1);
                a_state.bloodlineEarned = (std::min)(9999,
                    a_state.bloodlineEarned + 1);
            }
        });
    }

    void OnPlayerSemenExtracted(double a_units)
    {
        if (!Features::SecondaryEnabled() || a_units <= 0.0) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        const auto unitsPerLiter = static_cast<double>((std::max)(
            1, Config::Get().production.unitsPerLiter));
        double liters = a_units / unitsPerLiter;
        if (Factions::IsFuta(player)) {
            liters *= FutaExperienceMultiplier();
        }
        State::Mutate(player->GetFormID(), [liters](State::ActorState& a_state) {
            ensureEarned(a_state);
            a_state.bloodlineSemenProgress +=
                liters * pointValue(a_state, true);
            for (int guard = 0; guard < 1000; ++guard) {
                const double cost = nextCost(
                    Config::Get().bloodline.semenBaseLiters,
                    a_state.bloodlineSemenEarned);
                if (a_state.bloodlineSemenProgress < cost) {
                    break;
                }
                a_state.bloodlineSemenProgress -= cost;
                a_state.bloodlineSemenPoints = (std::min)(kPointsCap,
                    a_state.bloodlineSemenPoints + 1);
                a_state.bloodlineSemenEarned = (std::min)(9999,
                    a_state.bloodlineSemenEarned + 1);
            }
        });
    }

    double NextMilkPointCost(int a_earned)
    {
        return nextCost(Config::Get().bloodline.milkBaseLiters, a_earned);
    }

    double NextSemenPointCost(int a_earned)
    {
        return nextCost(Config::Get().bloodline.semenBaseLiters, a_earned);
    }

    int EffectiveEarned(std::uint32_t a_nodes, int a_points, int a_earned,
        NodeSex a_sex)
    {
        if (a_earned > 0) {
            return a_earned;
        }
        if (a_points == 0 && a_nodes == 0) {
            return 0;
        }
        return (std::clamp)(a_points + spentPoints(a_nodes, a_sex), 0, 9999);
    }

    int RankOf(std::uint64_t a_ranks, int a_slot)
    {
        return rankOfRaw(a_ranks, a_slot);
    }

    int RankOfNode(const NodeInfo& a_node, Node a_mask,
        std::uint64_t a_ranks)
    {
        if (a_node.slot >= kRankedSlots) {
            return (a_mask & a_node.bit) != 0 ? 1 : 0;
        }
        return rankOfRaw(a_ranks, a_node.slot);
    }

    std::uint64_t EffectiveRanks(std::uint32_t a_nodes,
        std::uint64_t a_ranks, NodeSex a_sex)
    {
        if (a_ranks != 0) {
            return a_ranks & kRankMask;
        }
        return ranksFromMask(a_nodes, a_sex);
    }

    MigratedRanks MigrateLegacy(std::uint32_t a_nodes,
        std::uint64_t a_ranks, NodeSex)
    {
        // Old six-row tree:
        //   bits 0-2   path 0 rows 1-3 (yield, quality, trade)
        //   bits 3-5   path 1 rows 1-3
        //   bits 6-8   path 2 rows 1-3
        //   bits 9-11  path 0 rows 4-6
        //   bits 12-14 path 1 rows 4-6
        //   bits 15-17 path 2 rows 4-6
        // Old rank packs use three bits at (path * 6 + row - 1) * 3.
        static constexpr std::array<int, 18> kLegacyToSlot{ {
            0, 6, 12, 0, 11, 2, 0, 11, 7,
            3, 9, 15, 8, 14, 5, 3, 14, 10
        } };
        static constexpr std::array<int, 16> kNewMax{ {
            1, 3, 3, 3, 3, 5, 3, 3, 3, 3, 5, 3, 3, 3, 3, 5
        } };

        MigratedRanks out;
        for (int oldBit = 0; oldBit < 18; ++oldBit) {
            if ((a_nodes & (1u << oldBit)) == 0) {
                continue;
            }
            const int path = oldBit < 9 ? oldBit / 3 : (oldBit - 9) / 3;
            const int row = oldBit < 9 ? oldBit % 3 + 1 :
                                        (oldBit - 9) % 3 + 4;
            const int oldRankSlot = (path * 6 + row - 1) * 3;
            int rank = static_cast<int>((a_ranks >> oldRankSlot) & 0x7u);
            if (rank <= 0) {
                rank = 1;
            }
            const int slot = kLegacyToSlot[oldBit];
            rank = (std::clamp)(rank, 1, kNewMax[slot]);
            out.nodes |= 1u << slot;
            const int shift = rankSlot(slot);
            const int current = static_cast<int>((out.ranks >> shift) & 0x7u);
            if (rank > current) {
                out.ranks = (out.ranks & ~(std::uint64_t{ 7 } << shift)) |
                            (static_cast<std::uint64_t>(rank) << shift);
            }
        }
        return out;
    }

    std::uint32_t PlayerNodes()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return 0;
        }
        const auto state = State::InspectBloodline(player->GetFormID());
        return state.exists ? state.nodes : 0;
    }

    std::uint32_t PlayerMaleNodes()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return 0;
        }
        const auto state = State::InspectBloodline(player->GetFormID());
        return state.exists ? state.maleNodes : 0;
    }

    int PlayerPoints()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return 0;
        }
        const auto state = State::InspectBloodline(player->GetFormID());
        return state.exists ? state.points : 0;
    }

    int PlayerSemenPoints()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return 0;
        }
        const auto state = State::InspectBloodline(player->GetFormID());
        return state.exists ? state.semenPoints : 0;
    }

    double PlayerProgress()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return 0.0;
        }
        const auto state = State::InspectBloodline(player->GetFormID());
        return state.exists ? state.progress : 0.0;
    }

    double PlayerSemenProgress()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return 0.0;
        }
        const auto state = State::InspectBloodline(player->GetFormID());
        return state.exists ? state.semenProgress : 0.0;
    }

    bool UnlockById(std::uint32_t a_id)
    {
        if (!Features::SecondaryEnabled()) {
            return false;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !Magelight::IsRegistered() || a_id >= kNodes.size()) {
            return false;
        }
        const auto& info = kNodes[a_id];
        const auto kind = DetectKind(player);
        const auto sex = DetectSex(player);
        SKSE::log::debug(
            "OME bloodline unlock id={} nodeKind={} playerKind={} nodeSex={} playerSex={}",
            a_id, static_cast<int>(info.kind), static_cast<int>(kind),
            static_cast<int>(info.sex), static_cast<int>(sex));
        if (info.kind != kind || !sexAllows(sex, info.sex)) {
            SKSE::log::debug("OME bloodline unlock rejected: kind/sex mismatch");
            return false;
        }

        const int gateLevel = info.requiredLevel > 0 ?
                                  (std::max)(1, info.requiredLevel / 4) :
                                  0;
        if (gateLevel > 0) {
            int level = 0;
            if (const auto state = State::Find(player->GetFormID()); state) {
                level = MaidLevel(*state, info.sex);
            }
            if (level < gateLevel) {
                SKSE::log::debug(
                    "OME bloodline unlock rejected: level gate {} (current {})",
                    gateLevel, level);
                return false;
            }
        }

        bool changed = false;
        std::uint64_t femaleRanks = 0;
        std::uint64_t maleRanks = 0;
        State::Mutate(player->GetFormID(), [&](State::ActorState& a_state) {
            ensureEarned(a_state);
            if (a_state.bloodlinePath != static_cast<std::uint8_t>(kind)) {
                (void)refundAndClear(a_state, NodeSex::Female);
                (void)refundAndClear(a_state, NodeSex::Male);
                a_state.bloodlinePath = static_cast<std::uint8_t>(kind);
            }
            auto& mask = info.sex == NodeSex::Male ?
                             a_state.bloodlineMaleNodes :
                             a_state.bloodlineNodes;
            auto& ranks = info.sex == NodeSex::Male ?
                              a_state.bloodlineMaleRanks :
                              a_state.bloodlineRanks;
            auto& points = info.sex == NodeSex::Male ?
                               a_state.bloodlineSemenPoints :
                               a_state.bloodlinePoints;
            if (ranks == 0 && mask != 0) {
                ranks = ranksFromMask(mask, info.sex);
            }

            const int slot = rankSlot(info.slot);
            int rank = info.slot >= kRankedSlots ?
                           ((mask & info.bit) != 0 ? 1 : 0) :
                           rankOfRaw(ranks, info.slot);
            if (rank == 0) {
                if (info.prerequisite != kNone &&
                    (mask & info.prerequisite) != info.prerequisite) {
                    SKSE::log::debug(
                        "OME bloodline unlock rejected: prerequisite missing");
                    return;
                }
                if (points < info.cost) {
                    SKSE::log::debug(
                        "OME bloodline unlock rejected: points {} < cost {}",
                        points, info.cost);
                    return;
                }
                points -= info.cost;
                mask |= info.bit;
                rank = 1;
                if (const auto trait = TraitForNode(info)) {
                    a_state.traits |= trait;
                }
            } else {
                if (rank >= info.maxRank) {
                    return;
                }
                if (points < 1) {
                    return;
                }
                points -= 1;
                ++rank;
            }
            if (info.slot < kRankedSlots) {
                ranks = (ranks & ~(std::uint64_t{ 7 } << slot)) |
                        (static_cast<std::uint64_t>(rank) << slot);
            }
            if (rank >= info.maxRank) {
                a_state.traits |=
                    OME::Traits::PassiveTraitBit(info.passive);
            }
            a_state.bloodlinePath = static_cast<std::uint8_t>(kind);
            femaleRanks = a_state.bloodlineRanks;
            maleRanks = a_state.bloodlineMaleRanks;
            changed = true;
        });
        SKSE::log::debug("OME bloodline unlock result={} pointsAfter={}",
            changed, PlayerPoints());
        if (changed) {
            const auto path = static_cast<std::uint8_t>(kind);
            (void)path;
        }
        return changed;
    }

    int MaidLevel(const State::ActorState& a_state, NodeSex a_sex)
    {
        const bool male = a_sex == NodeSex::Male;
        const int playerEarned = male ? a_state.bloodlineSemenEarned :
                                       a_state.bloodlineEarned;
        const int playerPoints = male ? a_state.bloodlineSemenPoints :
                                       a_state.bloodlinePoints;
        const auto playerNodes = male ? a_state.bloodlineMaleNodes :
                                       a_state.bloodlineNodes;
        const auto playerRanks = male ? a_state.bloodlineMaleRanks :
                                       a_state.bloodlineRanks;
        if (playerEarned > 0 || playerPoints > 0 || playerNodes != 0 ||
            playerRanks != 0) {
            return EffectiveEarned(playerNodes, playerPoints, playerEarned,
                a_sex);
        }

        const int npcEarned = male ? a_state.npcSemenEarned :
                                    a_state.npcMilkEarned;
        const int npcPoints = male ? a_state.npcSemenPoints :
                                    a_state.npcMilkPoints;
        const auto npcNodes = male ? a_state.npcSemenNodes :
                                    a_state.npcMilkNodes;
        return EffectiveEarned(npcNodes, npcPoints, npcEarned, a_sex);
    }

    double LevelProductionMultiplier(int a_level, bool a_semen)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        const int level = (std::clamp)(a_level, 0, 50);
        (void)a_semen;
        return 1.0 + level * 0.01;
    }

    double LevelQualityMultiplier(int a_level, bool a_semen)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        const int level = (std::clamp)(a_level, 0, 50);
        (void)a_semen;
        return 1.0 + level * 0.005;
    }

    double MilkProductionMultiplier(std::uint8_t a_path,
        std::uint64_t a_femaleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        if (a_femaleRanks == 0) {
            return 1.0;  // NPCs and characters with no female ranks
        }
        thread_local std::uint8_t cachedPath = 0xFF;
        thread_local std::uint64_t cachedRanks = ~0ull;
        thread_local double cachedValue = 1.0;
        if (cachedPath == a_path && cachedRanks == a_femaleRanks) {
            return cachedValue;
        }
        double multiplier = 1.0;
        for (const auto& node : kNodes) {
            if (static_cast<std::uint8_t>(node.kind) != a_path ||
                node.sex != NodeSex::Female ||
                node.productionPerRank == 0.0f) {
                continue;
            }
            multiplier += node.productionPerRank *
                          rankOfRaw(a_femaleRanks, node.slot);
        }
        cachedPath = a_path;
        cachedRanks = a_femaleRanks;
        cachedValue = (std::clamp)(multiplier, 0.5, 2.0);
        return cachedValue;
    }

    double SemenProductionMultiplier(std::uint8_t a_path,
        std::uint64_t a_maleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        if (a_maleRanks == 0) {
            return 1.0;
        }
        thread_local std::uint8_t cachedPath = 0xFF;
        thread_local std::uint64_t cachedRanks = ~0ull;
        thread_local double cachedValue = 1.0;
        if (cachedPath == a_path && cachedRanks == a_maleRanks) {
            return cachedValue;
        }
        double multiplier = 1.0;
        for (const auto& node : kNodes) {
            if (static_cast<std::uint8_t>(node.kind) != a_path ||
                node.sex != NodeSex::Male ||
                node.productionPerRank == 0.0f) {
                continue;
            }
            multiplier += node.productionPerRank *
                          rankOfRaw(a_maleRanks, node.slot);
        }
        cachedPath = a_path;
        cachedRanks = a_maleRanks;
        cachedValue = (std::clamp)(multiplier, 0.5, 2.0);
        return cachedValue;
    }

    double MilkQualityMultiplier(std::uint8_t a_path,
        std::uint64_t a_femaleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        if (a_femaleRanks == 0) {
            return 1.0;
        }
        thread_local std::uint8_t cachedPath = 0xFF;
        thread_local std::uint64_t cachedRanks = ~0ull;
        thread_local double cachedValue = 1.0;
        if (cachedPath == a_path && cachedRanks == a_femaleRanks) {
            return cachedValue;
        }
        double multiplier = 1.0;
        for (const auto& node : kNodes) {
            if (static_cast<std::uint8_t>(node.kind) != a_path ||
                node.sex != NodeSex::Female ||
                node.qualityPerRank == 0.0f) {
                continue;
            }
            multiplier += node.qualityPerRank *
                          rankOfRaw(a_femaleRanks, node.slot);
        }
        cachedPath = a_path;
        cachedRanks = a_femaleRanks;
        cachedValue = (std::clamp)(multiplier, 0.5, 2.0);
        return cachedValue;
    }

    double SemenQualityMultiplier(std::uint8_t a_path,
        std::uint64_t a_maleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 1.0;
        }
        if (a_maleRanks == 0) {
            return 1.0;
        }
        thread_local std::uint8_t cachedPath = 0xFF;
        thread_local std::uint64_t cachedRanks = ~0ull;
        thread_local double cachedValue = 1.0;
        if (cachedPath == a_path && cachedRanks == a_maleRanks) {
            return cachedValue;
        }
        double multiplier = 1.0;
        for (const auto& node : kNodes) {
            if (static_cast<std::uint8_t>(node.kind) != a_path ||
                node.sex != NodeSex::Male ||
                node.qualityPerRank == 0.0f) {
                continue;
            }
            multiplier += node.qualityPerRank *
                          rankOfRaw(a_maleRanks, node.slot);
        }
        cachedPath = a_path;
        cachedRanks = a_maleRanks;
        cachedValue = (std::clamp)(multiplier, 0.5, 2.0);
        return cachedValue;
    }

    double ShareBonus(std::uint8_t a_path, std::uint64_t a_femaleRanks,
        std::uint64_t a_maleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        if (a_femaleRanks == 0 && a_maleRanks == 0) {
            return 0.0;
        }
        double bonus = 0.0;
        for (const auto& node : kNodes) {
            if (static_cast<std::uint8_t>(node.kind) != a_path ||
                node.sharePerRank == 0.0f) {
                continue;
            }
            const auto ranks = node.sex == NodeSex::Male ?
                                   a_maleRanks :
                                   a_femaleRanks;
            bonus += node.sharePerRank *
                     rankOfRaw(ranks, node.slot);
        }
        return bonus;
    }

    namespace
    {
        [[nodiscard]] double passiveValue(std::uint8_t a_path,
            std::uint64_t a_ranks, NodeSex a_sex, Passive a_passive)
        {
            double value = 0.0;
            for (const auto& node : kNodes) {
                if (static_cast<std::uint8_t>(node.kind) != a_path ||
                    node.sex != a_sex || node.passive != a_passive) {
                    continue;
                }
                const int rank = rankOfRaw(a_ranks, node.slot);
                if (rank > 0) {
                    value += node.passivePerRank * rank;
                }
            }
            return value;
        }
    }

    double MilkSlowdownReduction(std::uint8_t a_path,
        std::uint64_t a_femaleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return (std::clamp)(
            passiveValue(a_path, a_femaleRanks, NodeSex::Female,
                Passive::Overflow),
            0.0, 1.0);
    }

    double SemenSlowdownReduction(std::uint8_t a_path,
        std::uint64_t a_maleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return (std::clamp)(
            passiveValue(a_path, a_maleRanks, NodeSex::Male,
                Passive::Overflow),
            0.0, 1.0);
    }

    double MilkDenseChance(std::uint8_t a_path,
        std::uint64_t a_femaleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return (std::clamp)(
            passiveValue(a_path, a_femaleRanks, NodeSex::Female,
                Passive::DenseChance),
            0.0, 100.0);
    }

    double SemenDenseChance(std::uint8_t a_path,
        std::uint64_t a_maleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return (std::clamp)(
            passiveValue(a_path, a_maleRanks, NodeSex::Male,
                Passive::DenseChance),
            0.0, 100.0);
    }

    double MilkMerchantFavor(std::uint8_t a_path,
        std::uint64_t a_femaleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return (std::clamp)(
            passiveValue(a_path, a_femaleRanks, NodeSex::Female,
                Passive::MerchantFavor),
            0.0, 100.0);
    }

    double SemenMerchantFavor(std::uint8_t a_path,
        std::uint64_t a_maleRanks)
    {
        if (!Features::SecondaryEnabled()) {
            return 0.0;
        }
        return (std::clamp)(
            passiveValue(a_path, a_maleRanks, NodeSex::Male,
                Passive::MerchantFavor),
            0.0, 100.0);
    }

    double ExtractionMultiplier(std::uint8_t a_path, std::uint64_t a_ranks,
        NodeSex a_sex)
    {
        if (!Features::SecondaryEnabled() || a_ranks == 0) {
            return 1.0;
        }
        return (std::clamp)(
            1.0 + passiveValue(a_path, a_ranks, a_sex, Passive::Extraction),
            1.0, 2.0);
    }
}




