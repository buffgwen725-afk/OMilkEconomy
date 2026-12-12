// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/State.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Locale.h"
#include "OME/Notifications.h"

#include <RE/C/Calendar.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <unordered_set>
#include <utility>

namespace
{
    using json = nlohmann::json;

    constexpr int kStateSchemaVersion = 3;

    [[nodiscard]] bool readStateFile(const std::filesystem::path& a_path,
        json& a_root)
    {
        std::ifstream stream(a_path);
        if (!stream) {
            return false;
        }
        try {
            stream >> a_root;
        } catch (const json::exception&) {
            return false;
        }
        return a_root.is_object() &&
               a_root.value("actors", json::object()).is_object();
    }

    [[nodiscard]] std::uint32_t parseFormID(std::string_view a_text)
    {
        try {
            return static_cast<std::uint32_t>(std::stoul(std::string(a_text), nullptr, 0));
        } catch (const std::exception&) {
            return 0;
        }
    }

    [[nodiscard]] std::string formatFormID(std::uint32_t a_formID)
    {
        return std::format("0x{:08X}", a_formID);
    }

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

    std::string messageText(SKSE::MessagingInterface::Message* a_message)
    {
        if (!a_message || !a_message->data || a_message->dataLen == 0) {
            return {};
        }
        const auto* text = static_cast<const char*>(a_message->data);
        const auto  maxLen = std::min<std::size_t>(a_message->dataLen, 4096);
        std::size_t len = 0;
        while (len < maxLen && text[len] != '\0') {
            ++len;
        }
        return std::string(text, len);
    }

    std::string saveNameFromMessage(SKSE::MessagingInterface::Message* a_message)
    {
        const auto raw = messageText(a_message);
        if (raw.empty() || raw.size() > 512) {
            return {};
        }
        for (const unsigned char c : raw) {
            if (c < 32 || c == 127) {
                return {};
            }
        }
        const auto stem = std::filesystem::path(raw).stem().string();
        if (stem.empty() || stem == "." || stem == "..") {
            return {};
        }
        return sanitize(stem);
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
            { "semenUnits", a_state.semenUnits },
            { "totalSemenProducedUnits", a_state.totalSemenProducedUnits },
            { "milkAddiction", a_state.milkAddiction },
            { "lastAddictionAt", a_state.lastAddictionAt },
            { "lastMilkDoseAt", a_state.lastMilkDoseAt },
            { "withdrawalNoticeAt", a_state.withdrawalNoticeAt },
            { "lastMilkedAt", a_state.lastMilkedAt },
            { "isMilkMaid", a_state.isMilkMaid },
            { "initialMilkMaidRolled", a_state.initialMilkMaidRolled },
            { "milkMaidSource", a_state.milkMaidSource },
            { "traits", a_state.traits },
            { "futaBloomApplied", a_state.futaBloomApplied },
            { "bloodlinePath", a_state.bloodlinePath },
            { "bloodlineVersion", a_state.bloodlineVersion },
            { "bloodlineNodes", a_state.bloodlineNodes },
            { "bloodlineRanks", a_state.bloodlineRanks },
            { "bloodlinePoints", a_state.bloodlinePoints },
            { "bloodlineProgress", a_state.bloodlineProgress },
            { "bloodlineEarned", a_state.bloodlineEarned },
            { "bloodlineMaleNodes", a_state.bloodlineMaleNodes },
            { "bloodlineMaleRanks", a_state.bloodlineMaleRanks },
            { "bloodlineSemenPoints", a_state.bloodlineSemenPoints },
            { "bloodlineSemenProgress", a_state.bloodlineSemenProgress },
            { "bloodlineSemenEarned", a_state.bloodlineSemenEarned },
            { "bloodlineBuffVersion", a_state.bloodlineBuffVersion },
            { "npcTreePath", a_state.npcTreePath },
            { "npcTreeVersion", a_state.npcTreeVersion },
            { "npcMilkNodes", a_state.npcMilkNodes },
            { "npcMilkRanks", a_state.npcMilkRanks },
            { "npcMilkPoints", a_state.npcMilkPoints },
            { "npcMilkProgress", a_state.npcMilkProgress },
            { "npcMilkEarned", a_state.npcMilkEarned },
            { "npcSemenNodes", a_state.npcSemenNodes },
            { "npcSemenRanks", a_state.npcSemenRanks },
            { "npcSemenPoints", a_state.npcSemenPoints },
            { "npcSemenProgress", a_state.npcSemenProgress },
            { "npcSemenEarned", a_state.npcSemenEarned },
            { "deceivedConversion", a_state.deceivedConversion },
            { "forcedConversion", a_state.forcedConversion },
            { "honestConversion", a_state.honestConversion },
            { "managedByPlayer", a_state.managedByPlayer },
            { "managedRole", a_state.managedRole },
            { "managedLocation", a_state.managedLocation },
            { "managedPendingGold", a_state.managedPendingGold },
            { "managedSince", a_state.managedSince },
            { "managedLastCollected", a_state.managedLastCollected },
            { "managedRefusedUntil", a_state.managedRefusedUntil },
            { "managedQuotaLiters", a_state.managedQuotaLiters },
            { "managedQuotaSold", a_state.managedQuotaSold },
            { "managedQuotaDay", a_state.managedQuotaDay },
            { "managedContractType", a_state.managedContractType },
    { "managedContractKind", a_state.managedContractKind },
    { "managedContractTarget", a_state.managedContractTarget },
    { "managedContractProgress", a_state.managedContractProgress },
    { "managedContractDeadline", a_state.managedContractDeadline },
    { "managedContractReward", a_state.managedContractReward },
    { "managedContractRenewals", a_state.managedContractRenewals },
    { "managementPoints", a_state.managementPoints },
    { "managementEarned", a_state.managementEarned },
    { "managementNodes", a_state.managementNodes },
    { "managementRanks", a_state.managementRanks },
            { "managedRefusalChance", a_state.managedRefusalChance },
            { "managedCutTalkUntil", a_state.managedCutTalkUntil },
            { "vendorSkill", a_state.vendorSkill },
            { "managedMorale", a_state.managedMorale },
            { "managedWorkTalkUntil", a_state.managedWorkTalkUntil },
            { "consumptionUnits", a_state.consumptionUnits },
            { "consumptionWindowStart", a_state.consumptionWindowStart },
            { "vendorCooldownUntil", a_state.vendorCooldownUntil },
            { "vendorSemenCooldownUntil", a_state.vendorSemenCooldownUntil },
            { "lastProductionAt", a_state.lastProductionAt }
        };
    }

    OME::State::ActorState jsonToActor(const json& a_entry)
    {
        OME::State::ActorState state;
        state.fullnessUnits = readValue(a_entry, "fullnessUnits", state.fullnessUnits);
        state.totalProducedUnits = readValue(a_entry, "totalProducedUnits", state.totalProducedUnits);
        state.semenUnits = readValue(a_entry, "semenUnits", state.semenUnits);
        state.totalSemenProducedUnits =
            readValue(a_entry, "totalSemenProducedUnits", state.totalSemenProducedUnits);
        state.milkAddiction = readValue(a_entry, "milkAddiction", state.milkAddiction);
        state.lastAddictionAt = readValue(a_entry, "lastAddictionAt", state.lastAddictionAt);
        state.lastMilkDoseAt = readValue(a_entry, "lastMilkDoseAt", state.lastMilkDoseAt);
        state.withdrawalNoticeAt =
            readValue(a_entry, "withdrawalNoticeAt", state.withdrawalNoticeAt);
        state.lastMilkedAt =
            readValue(a_entry, "lastMilkedAt", state.lastMilkedAt);
        state.isMilkMaid = readValue(a_entry, "isMilkMaid", state.isMilkMaid);
        state.initialMilkMaidRolled =
            readValue(a_entry, "initialMilkMaidRolled", state.initialMilkMaidRolled);
        state.milkMaidSource = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "milkMaidSource", state.milkMaidSource), 0, 3));
        state.traits = readValue<std::uint64_t>(
            a_entry, "traits", state.traits);
        state.futaBloomApplied =
            readValue(a_entry, "futaBloomApplied", state.futaBloomApplied);
        state.bloodlinePath = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "bloodlinePath", state.bloodlinePath), 0, 2));
        state.bloodlineVersion = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "bloodlineVersion",
                state.bloodlineVersion),
            0, 2));
        state.bloodlineNodes = static_cast<std::uint32_t>((std::clamp)(
            readValue<int>(a_entry, "bloodlineNodes",
                static_cast<int>(state.bloodlineNodes)),
            0, 0x3FFFF));
        state.bloodlinePoints = (std::clamp)(
            readValue<int>(a_entry, "bloodlinePoints", state.bloodlinePoints),
            0, 9999);
        state.bloodlineProgress = (std::clamp)(
            readValue(a_entry, "bloodlineProgress", state.bloodlineProgress),
            0.0, 1000000.0);
        state.bloodlineEarned = (std::clamp)(readValue<int>(a_entry,
            "bloodlineEarned", state.bloodlineEarned), 0, 9999);
        state.bloodlineRanks = (std::min)(
            readValue<std::uint64_t>(a_entry, "bloodlineRanks",
                state.bloodlineRanks),
            static_cast<std::uint64_t>(0x3FFFFFFFFFFFFFull));
        state.bloodlineMaleNodes = static_cast<std::uint32_t>((std::clamp)(
            readValue<int>(a_entry, "bloodlineMaleNodes",
                static_cast<int>(state.bloodlineMaleNodes)),
            0, 0x3FFFF));
        state.bloodlineMaleRanks = (std::min)(
            readValue<std::uint64_t>(a_entry, "bloodlineMaleRanks",
                state.bloodlineMaleRanks),
            static_cast<std::uint64_t>(0x3FFFFFFFFFFFFFull));
        state.bloodlineSemenPoints = (std::clamp)(readValue<int>(a_entry,
            "bloodlineSemenPoints", state.bloodlineSemenPoints), 0, 9999);
        state.bloodlineSemenProgress = (std::clamp)(
            readValue(a_entry, "bloodlineSemenProgress",
                state.bloodlineSemenProgress),
            0.0, 1000000.0);
        state.bloodlineSemenEarned = (std::clamp)(readValue<int>(a_entry,
            "bloodlineSemenEarned", state.bloodlineSemenEarned), 0, 9999);
        if (state.bloodlineVersion < 2) {
            const auto female = OME::Bloodline::MigrateLegacy(
                state.bloodlineNodes, state.bloodlineRanks,
                OME::Bloodline::NodeSex::Female);
            const auto male = OME::Bloodline::MigrateLegacy(
                state.bloodlineMaleNodes, state.bloodlineMaleRanks,
                OME::Bloodline::NodeSex::Male);
            state.bloodlineNodes = female.nodes;
            state.bloodlineRanks = female.ranks;
            state.bloodlineMaleNodes = male.nodes;
            state.bloodlineMaleRanks = male.ranks;
            state.bloodlineVersion = 2;
        }
        state.bloodlineNodes &= 0xFFFF;
        state.bloodlineMaleNodes &= 0xFFFF;
        state.bloodlineRanks &= OME::Bloodline::kRankMask;
        state.bloodlineMaleRanks &= OME::Bloodline::kRankMask;
        state.npcTreePath = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "npcTreePath", state.npcTreePath), 0, 2));
        state.npcTreeVersion = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "npcTreeVersion",
                state.npcTreeVersion),
            0, 1));
        state.npcMilkNodes = static_cast<std::uint32_t>((std::clamp)(
            readValue<int>(a_entry, "npcMilkNodes",
                static_cast<int>(state.npcMilkNodes)),
            0, 0xFFFF));
        state.npcMilkRanks = (std::min)(
            readValue<std::uint64_t>(a_entry, "npcMilkRanks",
                state.npcMilkRanks),
            OME::Bloodline::kRankMask);
        state.npcMilkPoints = (std::clamp)(readValue<int>(a_entry,
            "npcMilkPoints", state.npcMilkPoints), 0, 9999);
        state.npcMilkProgress = (std::clamp)(readValue(a_entry,
            "npcMilkProgress", state.npcMilkProgress), 0.0, 1000000.0);
        state.npcMilkEarned = (std::clamp)(readValue<int>(a_entry,
            "npcMilkEarned", state.npcMilkEarned), 0, 9999);
        state.npcSemenNodes = static_cast<std::uint32_t>((std::clamp)(
            readValue<int>(a_entry, "npcSemenNodes",
                static_cast<int>(state.npcSemenNodes)),
            0, 0xFFFF));
        state.npcSemenRanks = (std::min)(
            readValue<std::uint64_t>(a_entry, "npcSemenRanks",
                state.npcSemenRanks),
            OME::Bloodline::kRankMask);
        state.npcSemenPoints = (std::clamp)(readValue<int>(a_entry,
            "npcSemenPoints", state.npcSemenPoints), 0, 9999);
        state.npcSemenProgress = (std::clamp)(readValue(a_entry,
            "npcSemenProgress", state.npcSemenProgress), 0.0, 1000000.0);
        state.npcSemenEarned = (std::clamp)(readValue<int>(a_entry,
            "npcSemenEarned", state.npcSemenEarned), 0, 9999);
        state.bloodlineBuffVersion = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "bloodlineBuffVersion",
                state.bloodlineBuffVersion),
            0, 1));
        state.deceivedConversion = readValue(
            a_entry, "deceivedConversion", state.deceivedConversion);
        state.forcedConversion = readValue(
            a_entry, "forcedConversion", state.forcedConversion);
        state.honestConversion = readValue(
            a_entry, "honestConversion", state.honestConversion);
        state.managedByPlayer =
            readValue(a_entry, "managedByPlayer", state.managedByPlayer);
        state.managedRole = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "managedRole", state.managedRole), 0, 3));
        state.managedLocation =
            readValue(a_entry, "managedLocation", state.managedLocation);
        if (state.managedByPlayer && state.managedLocation.empty()) {
            // Dev-build migration: older saves stored 1/2/3 for the three
            // original markets. New assignments always store the actual name.
            switch (readValue<int>(a_entry, "managedAssignment", 0)) {
            case 1:
                state.managedLocation = "Whiterun";
                break;
            case 2:
                state.managedLocation = "Solitude";
                break;
            case 3:
                state.managedLocation = "Riften";
                break;
            default:
                break;
            }
        }
        state.managedPendingGold = readValue(
            a_entry, "managedPendingGold", state.managedPendingGold);
        state.managedSince =
            readValue(a_entry, "managedSince", state.managedSince);
        state.managedLastCollected = readValue(
            a_entry, "managedLastCollected", state.managedLastCollected);
        state.managedRefusedUntil = readValue(
            a_entry, "managedRefusedUntil", state.managedRefusedUntil);
        state.managedQuotaLiters = (std::clamp)(
            readValue<int>(a_entry, "managedQuotaLiters", state.managedQuotaLiters),
            0, 100);
        state.managedQuotaSold = (std::max)(0.0,
            readValue(a_entry, "managedQuotaSold", state.managedQuotaSold));
        state.managedQuotaDay = (std::max)(0,
            readValue<int>(a_entry, "managedQuotaDay", state.managedQuotaDay));
        state.managedContractType = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "managedContractType",
                state.managedContractType),
            0, 1));
        state.managedContractKind = static_cast<std::uint8_t>((std::clamp)(
            readValue<int>(a_entry, "managedContractKind",
                state.managedContractKind), 0, 3));
        state.managedContractTarget = (std::max)(0.0,
            readValue(a_entry, "managedContractTarget",
                state.managedContractTarget));
        state.managedContractProgress = (std::max)(0.0,
            readValue(a_entry, "managedContractProgress",
                state.managedContractProgress));
        state.managedContractDeadline = (std::max)(0.0,
            readValue(a_entry, "managedContractDeadline",
                state.managedContractDeadline));
        state.managedContractReward = (std::max)(0,
            readValue(a_entry, "managedContractReward",
                state.managedContractReward));
        state.managedContractRenewals = (std::max)(0,
            readValue(a_entry, "managedContractRenewals",
                state.managedContractRenewals));
        state.managementPoints = (std::max)(0,
            readValue(a_entry, "managementPoints", state.managementPoints));
        state.managementEarned = (std::max)(0,
            readValue(a_entry, "managementEarned", state.managementEarned));
        state.managementNodes = readValue(a_entry, "managementNodes",
            state.managementNodes);
        state.managementRanks = readValue(a_entry, "managementRanks",
            state.managementRanks);
        state.managedRefusalChance = (std::clamp)(readValue(a_entry,
            "managedRefusalChance", state.managedRefusalChance), 0.0, 0.90);
        state.managedCutTalkUntil = (std::max)(0.0, readValue(a_entry,
            "managedCutTalkUntil", state.managedCutTalkUntil));
        state.vendorSkill = (std::clamp)(readValue<int>(a_entry, "vendorSkill",
            state.vendorSkill), 0, 100);
        state.managedMorale = (std::clamp)(readValue(a_entry, "managedMorale",
            state.managedMorale), 0.0, 100.0);
        state.managedWorkTalkUntil = (std::max)(0.0, readValue(a_entry,
            "managedWorkTalkUntil", state.managedWorkTalkUntil));
        state.consumptionUnits = readValue(a_entry, "consumptionUnits", state.consumptionUnits);
        state.consumptionWindowStart = readValue(a_entry, "consumptionWindowStart", state.consumptionWindowStart);
        state.vendorCooldownUntil = readValue(a_entry, "vendorCooldownUntil", state.vendorCooldownUntil);
        state.vendorSemenCooldownUntil = readValue(a_entry, "vendorSemenCooldownUntil", state.vendorSemenCooldownUntil);
        state.lastProductionAt = readValue(a_entry, "lastProductionAt", state.lastProductionAt);
        return state;
    }

    // Idle non-Maid actor states whose only content is the regenerable male/
    // futa semen reserve. Pruned on load so visiting many cells does not leave
    // one full ActorState per male NPC in the save. Milk Maids, pregnant
    // producers, consumption/addiction and cooldown data are kept.
    bool isDisposableIdleState(const OME::State::ActorState& a_state)
    {
        return !a_state.isMilkMaid && !a_state.managedByPlayer &&
               a_state.managedRole == 0 &&
               a_state.managedLocation.empty() &&
               a_state.managedPendingGold <= 0.0001 &&
               a_state.managedQuotaLiters == 0 &&
               a_state.managedQuotaSold <= 0.0001 &&
               a_state.managedQuotaDay == 0 &&
               a_state.managedContractKind == 0 &&
               a_state.managedContractTarget <= 0.0001 &&
               a_state.managedContractProgress <= 0.0001 &&
               a_state.managementPoints == 0 &&
               a_state.managementNodes == 0 &&
               a_state.milkMaidSource == 0 && a_state.traits == 0 &&
               a_state.bloodlinePath == 0 && a_state.bloodlineNodes == 0 &&
               a_state.bloodlinePoints == 0 && a_state.bloodlineProgress <= 0.0001 &&
               a_state.npcTreeVersion == 0 && a_state.npcMilkNodes == 0 &&
               a_state.npcSemenNodes == 0 && a_state.npcMilkPoints == 0 &&
               a_state.npcSemenPoints == 0 &&
               a_state.npcMilkProgress <= 0.0001 &&
               a_state.npcSemenProgress <= 0.0001 &&
               !a_state.deceivedConversion &&
               !a_state.forcedConversion && !a_state.honestConversion &&
               a_state.fullnessUnits <= 0.0001 && a_state.totalProducedUnits <= 0.0001 &&
               a_state.milkAddiction <= 0.0001 && a_state.consumptionUnits <= 0.0001 &&
               a_state.consumptionWindowStart <= 0.0001 &&
               a_state.managedCutTalkUntil <= 0.0001 &&
               a_state.vendorSkill == 50 &&
               std::abs(a_state.managedMorale - 50.0) <= 0.0001 &&
               a_state.managedWorkTalkUntil <= 0.0001 &&
               a_state.vendorCooldownUntil <= 0.0001 &&
               a_state.vendorSemenCooldownUntil <= 0.0001;
    }
}

namespace OME::State
{
    namespace
    {
        std::mutex                              mutex_;
        std::unordered_map<std::uint32_t, ActorState> actors_;
        std::vector<MilkMaidRoll>               milkMaidRolls_;
        std::unordered_map<std::uint32_t, bool> milkMaidRollCache_;
        std::vector<std::uint32_t>              milkMaidRules_;
        std::unordered_set<std::uint32_t>       milkMaidRuleCache_;
        std::array<MarketState, 10>             market_{};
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
                // Flush the OUTGOING save under its own folder before switching
                // names. The incoming name is applied afterwards; kPostLoadGame
                // carries a bool, not a path, and Load() reads the new folder.
                Save();
                if (const auto name = saveNameFromMessage(a_message); !name.empty()) {
                    SetSaveName(name);
                }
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
                // The game has already written its .ess. Clone the live snapshot
                // into the save's own folder (force: the state may be clean when
                // saving right after a load). Named saves may arrive without a
                // path/extension, so any plausible payload is accepted.
                if (const auto name = saveNameFromMessage(a_message); !name.empty()) {
                    SetSaveName(name);
                }
                Save(true);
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
        bool stateLoaded = readStateFile(*path, root);
        if (!stateLoaded) {
            const auto backup = path->parent_path() / "state.json.bak";
            if (std::filesystem::exists(backup) &&
                readStateFile(backup, root)) {
                SKSE::log::warn(
                    "OME: state.json invalid; recovered from backup {}",
                    backup.string());
                stateLoaded = true;
            }
        }
        if (!stateLoaded) {
            const auto text = Locale::Get("state.error");
            SKSE::log::warn("OME: {}", text);
            Notifications::Queue(Notifications::Level::Warning, text);
            Clear();
            return;
        }

        const int schemaVersion = root.value("schemaVersion", 1);
        if (schemaVersion > kStateSchemaVersion) {
            SKSE::log::warn(
                "OME: state schema v{} is newer than v{}; loading known fields",
                schemaVersion, kStateSchemaVersion);
        } else if (schemaVersion < kStateSchemaVersion) {
            SKSE::log::info("OME: migrating state schema v{} -> v{}",
                schemaVersion, kStateSchemaVersion);
        }

        std::unordered_map<std::uint32_t, ActorState> loaded;
        for (const auto& [key, entry] : root.value("actors", json::object()).items()) {
            const auto id = parseFormID(key);
            if (id != 0) {
                loaded.emplace(id, jsonToActor(entry));
            }
        }

        std::unordered_map<std::uint32_t, bool> rollMap;
        std::vector<std::uint32_t>              rollOrder;
        if (const auto it = root.find("milkMaidRolls"); it != root.end() && it->is_array()) {
            for (const auto& item : *it) {
                if (!item.is_object()) {
                    continue;
                }
                const auto id = parseFormID(item.value("id", std::string{}));
                if (id == 0) {
                    continue;
                }
                if (rollMap.emplace(id, item.value("selected", false)).second) {
                    rollOrder.push_back(id);
                }
            }
        }

        // Migration from the old per-actor initialMilkMaidRolled flag.
        for (auto& [id, state] : loaded) {
            if (state.initialMilkMaidRolled &&
                rollMap.emplace(id, state.isMilkMaid).second) {
                rollOrder.push_back(id);
            }
            if (state.milkMaidSource == 0 && state.isMilkMaid) {
                state.milkMaidSource = state.initialMilkMaidRolled ? 1 : 2;
            }
        }

        // Drop idle non-Maid states (regenerable NPC semen reserves) and old
        // per-actor entries that only carried the roll marker. The roll list
        // above is the source of truth and keeps the save small.
        std::size_t pruned = 0;
        for (auto it = loaded.begin(); it != loaded.end();) {
            const bool keepPlayer = it->first == 0x14;  // never discard the player
            if (!keepPlayer && isDisposableIdleState(it->second)) {
                it = loaded.erase(it);
                ++pruned;
            } else {
                ++it;
            }
        }

        std::vector<std::uint32_t>        ruleOrder;
        std::unordered_set<std::uint32_t> ruleSet;
        if (const auto it = root.find("milkMaidRules"); it != root.end() && it->is_array()) {
            for (const auto& item : *it) {
                if (!item.is_string()) {
                    continue;
                }
                const auto id = parseFormID(item.get<std::string>());
                if (id != 0 && ruleSet.insert(id).second) {
                    ruleOrder.push_back(id);
                }
            }
        }

        std::array<MarketState, 10> loadedMarket{};
        if (const auto it = root.find("market"); it != root.end() && it->is_array()) {
            for (const auto& item : *it) {
                if (!item.is_object()) {
                    continue;
                }
                const int city = item.value("city", -1);
                if (city < 0 ||
                    city >= static_cast<int>(loadedMarket.size())) {
                    continue;
                }
                loadedMarket[city].soldUnits =
                    readValue(item, "soldUnits", 0.0);
                loadedMarket[city].updatedAt =
                    readValue(item, "updatedAt", 0.0);
            }
        }

        std::vector<MilkMaidRoll> rolls;
        rolls.reserve(rollOrder.size());
        for (const auto id : rollOrder) {
            rolls.push_back({ id, rollMap[id] });
        }

        {
            std::lock_guard lock(mutex_);
            actors_ = std::move(loaded);
            milkMaidRollCache_ = std::move(rollMap);
            milkMaidRolls_ = std::move(rolls);
            milkMaidRuleCache_ = std::move(ruleSet);
            milkMaidRules_ = std::move(ruleOrder);
            market_ = loadedMarket;
            dirty_ = pruned > 0;
            ++generation_;
        }

        if (pruned > 0) {
            SKSE::log::info("OME: pruned {} idle/roll-only actor states; rolls={}", pruned,
                rollOrder.size());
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
            for (const auto& [id, state] : actors_) {
                actors[formatFormID(id)] = actorToJson(state);
            }

            auto rolls = json::array();
            auto sortedRolls = milkMaidRolls_;
            std::sort(sortedRolls.begin(), sortedRolls.end(),
                [](const MilkMaidRoll& a_left, const MilkMaidRoll& a_right) {
                    return a_left.formID < a_right.formID;
                });
            for (const auto& roll : sortedRolls) {
                rolls.push_back({
                    { "id", formatFormID(roll.formID) },
                    { "selected", roll.selected }
                });
            }

            auto rules = json::array();
            auto sortedRules = milkMaidRules_;
            std::sort(sortedRules.begin(), sortedRules.end());
            for (const auto id : sortedRules) {
                rules.push_back(formatFormID(id));
            }

            auto market = json::array();
            for (int i = 0; i < static_cast<int>(market_.size()); ++i) {
                if (market_[i].soldUnits <= 0.0001 &&
                    market_[i].updatedAt <= 0.0) {
                    continue;
                }
                market.push_back({
                    { "city", i },
                    { "soldUnits", market_[i].soldUnits },
                    { "updatedAt", market_[i].updatedAt }
                });
            }

            payload = {
                { "schemaVersion", kStateSchemaVersion },
                { "saveName", folderName },
                { "actors", std::move(actors) },
                { "milkMaidRolls", std::move(rolls) },
                { "milkMaidRules", std::move(rules) },
                { "market", std::move(market) }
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
        const auto backupPath = folder / "state.json.bak";
        if (std::filesystem::exists(path)) {
            json existing;
            if (readStateFile(path, existing)) {
                std::error_code backupEc;
                std::filesystem::copy_file(path, backupPath,
                    std::filesystem::copy_options::overwrite_existing,
                    backupEc);
                if (backupEc) {
                    SKSE::log::warn(
                        "OME: could not back up state.json: {}",
                        backupEc.message());
                }
            }
        }
        const auto tmpPath = folder / "state.json.tmp";
        std::ofstream stream(tmpPath, std::ios::trunc);
        if (!stream) {
            SKSE::log::error("OME: cannot write {}", tmpPath.string());
            return false;
        }
        stream << payload.dump() << '\n';
        stream.close();
        if (!stream) {
            SKSE::log::error("OME: failed while writing {}", tmpPath.string());
            return false;
        }

        // Replace the live file only after the new payload is fully written.
        // If rename cannot replace (Windows), fall back to an overwrite copy.
        std::error_code replaceEc;
        std::filesystem::rename(tmpPath, path, replaceEc);
        if (replaceEc) {
            std::error_code copyEc;
            std::filesystem::copy_file(tmpPath, path,
                std::filesystem::copy_options::overwrite_existing, copyEc);
            if (!copyEc) {
                std::error_code removeEc;
                std::filesystem::remove(tmpPath, removeEc);
                replaceEc.clear();
            }
        }
        if (replaceEc) {
            SKSE::log::error("OME: cannot replace {}: {}", path.string(), replaceEc.message());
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
        return GetOrCreate(parseFormID(a_actorKey));
    }

    ActorState& GetOrCreate(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        auto [it, inserted] = actors_.try_emplace(a_actorID);
        if (inserted) {
            it->second.bloodlineVersion = 2;
        }
        return it->second;
    }

    namespace Detail
    {
        void MutateImpl(std::uint32_t a_actorID, Mutator a_fn, void* a_context)
        {
            {
                std::lock_guard lock(mutex_);
                auto [it, inserted] = actors_.try_emplace(a_actorID);
                if (inserted) {
                    it->second.bloodlineVersion = 2;
                }
                auto& state = it->second;
                if (a_fn) {
                    a_fn(state, a_context);
                }
                dirty_ = true;
                ++generation_;
            }
            if (writeMode_ == WriteMode::Immediate) {
                scheduleWrite();
            }
        }
    }

    std::optional<ActorState> Find(const std::string& a_actorKey)
    {
        return Find(parseFormID(a_actorKey));
    }

    std::optional<ActorState> Find(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    ProductionInfo InspectProduction(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return {};
        }
        return { true, it->second.isMilkMaid, it->second.lastProductionAt };
    }

    BloodlineInfo InspectBloodline(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return {};
        }
        const auto& state = it->second;
        return { true, state.bloodlinePath, state.bloodlineNodes,
            state.bloodlinePoints, state.bloodlineProgress,
            state.bloodlineBuffVersion, state.bloodlineMaleNodes,
            state.bloodlineRanks, state.bloodlineMaleRanks,
            state.bloodlineSemenPoints, state.bloodlineSemenProgress,
            state.bloodlineEarned, state.bloodlineSemenEarned };
    }

    NpcTreeInfo InspectNpcTree(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return {};
        }
        const auto& state = it->second;
        return { true, state.npcTreePath, state.npcTreeVersion,
            state.managedByPlayer, state.isMilkMaid, state.npcMilkNodes,
            state.npcMilkRanks, state.npcMilkPoints, state.npcMilkProgress,
            state.npcMilkEarned, state.npcSemenNodes, state.npcSemenRanks,
            state.npcSemenPoints, state.npcSemenProgress,
            state.npcSemenEarned };
    }

    ManagementInfo InspectManagement(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return {};
        }
        const auto& state = it->second;
        return { true, state.isMilkMaid, state.managedByPlayer,
            state.managedRole, state.managedLocation, state.traits,
            state.managedPendingGold,
            state.managedQuotaLiters, state.managedQuotaSold,
            state.npcTreeVersion, state.npcMilkNodes,
            state.npcSemenNodes, state.managedContractType,
            state.managedContractKind, state.managedContractTarget,
            state.managedContractProgress, state.managedContractDeadline,
            state.managedContractReward, state.managedContractRenewals,
            state.managedRefusalChance, state.vendorSkill,
            state.managedMorale };
    }

    TraitInfo InspectTraits(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return {};
        }
        return { true, it->second.traits };
    }

    ReadinessInfo InspectReadiness(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return {};
        }
        const auto& state = it->second;
        return { true, state.isMilkMaid, state.totalProducedUnits,
            state.fullnessUnits, state.semenUnits,
            state.totalSemenProducedUnits };
    }

    HudInfo InspectHud(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        const auto it = actors_.find(a_actorID);
        if (it == actors_.end()) {
            return {};
        }
        const auto& state = it->second;
        return { true, state.isMilkMaid, state.totalProducedUnits,
            state.fullnessUnits, state.semenUnits,
            state.totalSemenProducedUnits, state.milkAddiction,
            state.consumptionUnits, state.consumptionWindowStart };
    }

    std::vector<std::uint32_t> Actors()
    {
        std::lock_guard lock(mutex_);
        std::vector<std::uint32_t> ids;
        ids.reserve(actors_.size());
        for (const auto& [id, _] : actors_) {
            ids.push_back(id);
        }
        return ids;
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

    std::optional<std::filesystem::path> FilePath()
    {
        std::lock_guard lock(mutex_);
        return statePath();
    }

    int SchemaVersion() noexcept
    {
        return kStateSchemaVersion;
    }

    MarketState InspectMarket(int a_city)
    {
        std::lock_guard lock(mutex_);
        if (a_city < 0 || a_city >= static_cast<int>(market_.size())) {
            return {};
        }
        return market_[a_city];
    }

    void AddMarketSale(int a_city, double a_units, double a_now)
    {
        if (a_city < 0 || a_city >= static_cast<int>(market_.size()) ||
            a_units <= 0.0) {
            return;
        }
        const auto& economy = Config::Get().economy;
        if (!economy.marketSaturationEnabled) {
            return;
        }

        std::lock_guard lock(mutex_);
        auto& market = market_[a_city];
        double sold = market.soldUnits;
        if (market.updatedAt > 0.0 && a_now >= market.updatedAt) {
            const double recovery = economy.marketSaturationRecoveryHours;
            if (recovery > 0.0) {
                sold *= (std::max)(0.0,
                    1.0 - (a_now - market.updatedAt) / recovery);
            }
        } else {
            // Game-time reset (load/new game): drop the stale volume.
            sold = 0.0;
        }
        market.soldUnits = sold + a_units;
        market.updatedAt = a_now;
        dirty_ = true;
        ++generation_;
    }

    void ResetMarket()
    {
        std::lock_guard lock(mutex_);
        market_.fill(MarketState{});
        dirty_ = true;
        ++generation_;
    }

    bool IsDirty()
    {
        std::lock_guard lock(mutex_);
        return dirty_;
    }

    bool HasState(const std::string& a_actorKey)
    {
        return HasState(parseFormID(a_actorKey));
    }

    bool HasState(std::uint32_t a_actorID)
    {
        std::lock_guard lock(mutex_);
        return actors_.find(a_actorID) != actors_.end();
    }

    std::size_t ActorCount()
    {
        std::lock_guard lock(mutex_);
        return actors_.size();
    }

    std::vector<std::uint32_t> ActorIDs()
    {
        std::lock_guard lock(mutex_);
        std::vector<std::uint32_t> ids;
        ids.reserve(actors_.size());
        for (const auto& [id, state] : actors_) {
            ids.push_back(id);
        }
        return ids;
    }

    std::uint32_t ParseKey(std::string_view a_actorKey)
    {
        return parseFormID(a_actorKey);
    }

    std::size_t PruneIdleExcept(const std::vector<std::uint32_t>& a_keep)
    {
        const std::unordered_set<std::uint32_t> keepSet(a_keep.begin(), a_keep.end());
        std::size_t pruned = 0;
        {
            std::lock_guard lock(mutex_);
            for (auto it = actors_.begin(); it != actors_.end();) {
                const bool keep = it->first == 0x14 || keepSet.contains(it->first);
                if (!keep && isDisposableIdleState(it->second)) {
                    it = actors_.erase(it);
                    ++pruned;
                } else {
                    ++it;
                }
            }
            if (pruned > 0) {
                dirty_ = true;
                ++generation_;
            }
        }
        if (pruned > 0 && writeMode_ == WriteMode::Immediate) {
            scheduleWrite();
        }
        return pruned;
    }

    bool HasMilkMaidRoll(std::uint32_t a_formID)
    {
        std::lock_guard lock(mutex_);
        return milkMaidRollCache_.find(a_formID) != milkMaidRollCache_.end();
    }

    bool GetMilkMaidRoll(std::uint32_t a_formID, bool& a_selected)
    {
        std::lock_guard lock(mutex_);
        const auto it = milkMaidRollCache_.find(a_formID);
        if (it == milkMaidRollCache_.end()) {
            return false;
        }
        a_selected = it->second;
        return true;
    }

    void SetMilkMaidRoll(std::uint32_t a_formID, bool a_selected)
    {
        std::lock_guard lock(mutex_);
        if (const auto it = milkMaidRollCache_.find(a_formID); it != milkMaidRollCache_.end()) {
            it->second = a_selected;
            for (auto& roll : milkMaidRolls_) {
                if (roll.formID == a_formID) {
                    roll.selected = a_selected;
                    break;
                }
            }
        } else {
            milkMaidRollCache_.emplace(a_formID, a_selected);
            milkMaidRolls_.push_back({ a_formID, a_selected });
        }
        dirty_ = true;
        ++generation_;
    }

    void ClearMilkMaidRolls()
    {
        std::lock_guard lock(mutex_);
        milkMaidRollCache_.clear();
        milkMaidRolls_.clear();
        dirty_ = true;
        ++generation_;
    }

    std::vector<MilkMaidRoll> MilkMaidRolls()
    {
        std::lock_guard lock(mutex_);
        return milkMaidRolls_;
    }

    bool IsMilkMaidRule(std::uint32_t a_formID)
    {
        std::lock_guard lock(mutex_);
        return milkMaidRuleCache_.find(a_formID) != milkMaidRuleCache_.end();
    }

    void AddMilkMaidRule(std::uint32_t a_formID)
    {
        std::lock_guard lock(mutex_);
        if (milkMaidRuleCache_.insert(a_formID).second) {
            milkMaidRules_.push_back(a_formID);
            dirty_ = true;
            ++generation_;
        }
    }

    void RemoveMilkMaidRule(std::uint32_t a_formID)
    {
        std::lock_guard lock(mutex_);
        if (milkMaidRuleCache_.erase(a_formID) > 0) {
            milkMaidRules_.erase(
                std::remove(milkMaidRules_.begin(), milkMaidRules_.end(), a_formID),
                milkMaidRules_.end());
            dirty_ = true;
            ++generation_;
        }
    }

    std::vector<std::uint32_t> MilkMaidRules()
    {
        std::lock_guard lock(mutex_);
        return milkMaidRules_;
    }

    void Clear()
    {
        std::lock_guard lock(mutex_);
        actors_.clear();
        milkMaidRollCache_.clear();
        milkMaidRolls_.clear();
        milkMaidRuleCache_.clear();
        milkMaidRules_.clear();
        market_.fill(MarketState{});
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
