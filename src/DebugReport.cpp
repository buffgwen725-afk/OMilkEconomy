// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/DebugReport.h"

#include "OME/Config.h"
#include "OME/Consent.h"
#include "OME/Driver.h"
#include "OME/Engine.h"
#include "OME/Guards.h"
#include "OME/Integrations.h"
#include "OME/Management.h"
#include "OME/Market.h"
#include "OME/Quality.h"
#include "OME/State.h"
#include "OME/Traits.h"
#include "OME/Withdrawal.h"

#include <RE/A/Actor.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESForm.h>
#include <SKSE/Interfaces.h>
#include <SKSE/Logger.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <utility>

namespace
{
    using json = nlohmann::json;

    [[nodiscard]] std::string pathString(
        const std::optional<std::filesystem::path>& a_path)
    {
        return a_path ? a_path->string() : std::string{};
    }

    [[nodiscard]] const char* guardName(OME::Guards::Status a_status)
    {
        using Status = OME::Guards::Status;
        switch (a_status) {
        case Status::Ready:
            return "ready";
        case Status::Degraded:
            return "degraded";
        case Status::Blocked:
            return "blocked";
        default:
            return "pending";
        }
    }
}

namespace OME::DebugReport
{
    std::optional<std::filesystem::path> WriteSnapshot()
    {
        const auto user = OME::Config::Directory();
        if (!user) {
            SKSE::log::warn("OME: debug snapshot skipped; user directory unavailable");
            return std::nullopt;
        }

        const auto& cfg = OME::Config::Get();
        const auto  now = OME::State::CurrentGameTime();
        json        root;

        const auto* declaration = SKSE::PluginDeclaration::GetSingleton();
        root["plugin"] = {
            { "name", "OMilkEconomy" },
            { "version", declaration ?
                             declaration->GetVersion().string(".") :
                             std::string("0.0.1-dev") }
        };
        root["generated"] = {
            { "gameHours", now },
            { "save", OME::State::SaveName() }
        };

        const auto settingsPath = OME::Config::SourcePath();
        const auto statePath = OME::State::FilePath();
        json       storage;
        storage["userDirectory"] = pathString(user);
        storage["dataDirectory"] = pathString(OME::Config::DataDirectory());
        storage["settingsPath"] = settingsPath.empty() ?
                                      std::string{} :
                                      settingsPath.string();
        storage["settingsUsingDefaults"] = OME::Config::UsingDefaults();
        storage["settingsSchema"] = OME::Config::SchemaVersion();
        storage["statePath"] = pathString(statePath);
        storage["stateSchema"] = OME::State::SchemaVersion();
        storage["stateBackup"] =
            statePath &&
            std::filesystem::exists(statePath->parent_path() / "state.json.bak");
        storage["settingsBackup"] =
            !settingsPath.empty() &&
            std::filesystem::exists(settingsPath.parent_path() /
                                    "settings.json.bak");
        root["storage"] = storage;

        root["guards"] = {
            { "status", guardName(OME::Guards::GetStatus()) },
            { "skseVersion", std::format("0x{:08X}", OME::Guards::SKSEVersion()) },
            { "ostimVersion", std::format("0x{:08X}", OME::Guards::OStimVersion()) }
        };

        json integrations = json::array();
        for (const auto& definition : OME::Integrations::Definitions) {
            integrations.push_back({
                { "name", std::string(definition.name) },
                { "detected", OME::Integrations::IsDetected(definition.id) },
                { "active", OME::Integrations::IsActive(definition.id) }
            });
        }
        root["integrations"] = integrations;

        root["state"] = {
            { "trackedActors", OME::State::ActorCount() },
            { "dirty", OME::State::IsDirty() },
            { "immediateWrites", OME::State::GetWriteMode() ==
                                     OME::State::WriteMode::Immediate }
        };

        json market = json::array();
        for (int i = 1; i < 10; ++i) {
            const auto city = static_cast<OME::Market::City>(i);
            const auto snapshot = OME::State::InspectMarket(i);
            if (snapshot.updatedAt <= 0.0 && snapshot.soldUnits <= 0.0) {
                continue;
            }
            market.push_back({
                { "city", OME::Market::CityName(city) },
                { "soldUnits", snapshot.soldUnits },
                { "updatedAt", snapshot.updatedAt },
                { "saturation",
                    OME::Market::SaturationMultiplier(city, now) }
            });
        }
        root["market"] = std::move(market);

        const auto tick = OME::Driver::GetTickStats();
        root["tick"] = {
            { "lastTickMs", tick.lastTickMs },
            { "lastAdvanced", tick.lastAdvanced },
            { "catchupQueued", tick.catchupQueued },
            { "lastGameTime", tick.lastGameTime }
        };

        root["settings"] = {
            { "language", cfg.general.language },
            { "unitsPerLiter", cfg.production.unitsPerLiter },
            { "npcSaleThresholdPercent", cfg.economy.npcSaleThresholdPercent },
            { "npcPurchaseBaseChancePercent",
                cfg.economy.npcPurchaseBaseChancePercent },
            { "marketSaturationEnabled",
                cfg.economy.marketSaturationEnabled },
            { "marketSaturationPenaltyPerLiterPercent",
                cfg.economy.marketSaturationPenaltyPerLiterPercent },
            { "marketSaturationMaxPenaltyPercent",
                cfg.economy.marketSaturationMaxPenaltyPercent },
            { "marketSaturationRecoveryHours",
                cfg.economy.marketSaturationRecoveryHours },
            { "cutTalkCooldownHours", cfg.economy.cutTalkCooldownHours },
            { "workTalkCooldownHours", cfg.economy.workTalkCooldownHours },
            { "addictionDecayPercentPerDay",
                cfg.addiction.decayPercentPerDay },
            { "withdrawalEnabled", cfg.addiction.withdrawalEnabled },
            { "withdrawalThresholdPercent",
                cfg.addiction.withdrawalThresholdPercent },
            { "withdrawalAfterHours", cfg.addiction.withdrawalAfterHours },
            { "withdrawalSpeechPenalty",
                cfg.addiction.withdrawalSpeechPenalty },
            { "withdrawalSalePenaltyPercent",
                cfg.addiction.withdrawalSalePenaltyPercent },
            { "consentEnabled", cfg.dialogue.consentEnabled },
            { "consentCombatBlock", cfg.dialogue.consentCombatBlock },
            { "consentRelationshipEnabled",
                cfg.dialogue.consentRelationshipEnabled },
            { "consentRecentMilkingHours",
                cfg.dialogue.consentRecentMilkingHours },
            { "consentRecentMilkingPenaltyPercent",
                cfg.dialogue.consentRecentMilkingPenaltyPercent },
            { "consentArousalBonusPercent",
                cfg.dialogue.consentArousalBonusPercent },
            { "consentArousalThresholdPercent",
                cfg.dialogue.consentArousalThresholdPercent },
            { "portraitsResolution", cfg.portraits.resolution }
        };

        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            json p;
            p["formID"] = std::format("0x{:08X}", player->GetFormID());
            const char* playerName = player->GetDisplayFullName();
            p["name"] = playerName && *playerName ? playerName : "Player";

            if (const auto state = OME::State::Find(player->GetFormID()); state) {
                const double capacity =
                    OME::Engine::CapacityUnits(state->totalProducedUnits);
                const double semenCapacity =
                    OME::Engine::SemenCapacityUnits(state->totalSemenProducedUnits);
                const double unitsPerLiter = static_cast<double>(
                    (std::max)(1, cfg.production.unitsPerLiter));

                p["fullnessUnits"] = state->fullnessUnits;
                p["capacityUnits"] = capacity;
                p["fullnessPercent"] = capacity > 0.0 ?
                                           state->fullnessUnits / capacity * 100.0 :
                                           0.0;
                p["totalProducedUnits"] = state->totalProducedUnits;
                p["milkLiters"] = state->totalProducedUnits / unitsPerLiter;
                p["semenUnits"] = state->semenUnits;
                p["semenCapacityUnits"] = semenCapacity;
                p["semenPercent"] = semenCapacity > 0.0 ?
                                        state->semenUnits / semenCapacity * 100.0 :
                                        0.0;
                p["totalSemenProducedUnits"] = state->totalSemenProducedUnits;
                p["semenLiters"] = state->totalSemenProducedUnits / unitsPerLiter;
                p["milkAddiction"] = state->milkAddiction;
                p["milkAddictionPercent"] = state->milkAddiction * 100.0;
                p["withdrawal"] = OME::Withdrawal::Percent(player);
                p["withdrawalSpeechPenalty"] =
                    OME::Withdrawal::SpeechPenalty(player);
                p["isMilkMaid"] = state->isMilkMaid;
                p["traits"] = OME::Traits::Summary(state->traits);
                p["traitCount"] = OME::Traits::Count(state->traits);
                p["traitMask"] = state->traits;
                p["bloodlinePath"] = state->bloodlinePath;
                p["bloodlineNodes"] = state->bloodlineNodes;
                p["bloodlineRanks"] = state->bloodlineRanks;
                p["bloodlinePoints"] = state->bloodlinePoints;

                const auto milkQuality = OME::Quality::ForMilk(*state);
                const auto semenQuality = OME::Quality::ForSemen(*state);
                p["milkQuality"] = {
                    { "multiplier", milkQuality.multiplier },
                    { "tier", OME::Quality::TierLabel(milkQuality.tier) }
                };
                p["semenQuality"] = {
                    { "multiplier", semenQuality.multiplier },
                    { "tier", OME::Quality::TierLabel(semenQuality.tier) }
                };
            }

            const auto city = OME::Market::FromLocation(
                OME::Management::LocationName(player));
            p["market"] = {
                { "city", OME::Market::CityName(city) },
                { "priceMultiplier", OME::Market::PriceMultiplier(city) },
                { "saturation",
                    OME::Market::SaturationMultiplier(city, now) },
                { "milkTrend", OME::Market::DemandTrend(city, true, now) },
                { "semenTrend", OME::Market::DemandTrend(city, false, now) }
            };
            root["player"] = p;
        }

        json maids = json::array();
        for (const auto& entry : OME::Management::ListManaged()) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(entry.formID);
            const char* actorName = actor ? actor->GetDisplayFullName() : nullptr;
            json m;
            m["formID"] = std::format("0x{:08X}", entry.formID);
            m["name"] = actorName && *actorName ? actorName : "Unknown NPC";
            m["location"] = entry.location;
            m["follower"] = entry.follower;
            m["pendingGold"] = entry.pendingGold;
            m["contract"] = entry.contractType == 1 ? "slavery" : "standard";
            m["refusalChance"] = entry.refusalChance;
            m["vendorSkill"] = entry.vendorSkill;
            m["morale"] = entry.morale;
            m["role"] = OME::Management::RoleLabel(
                static_cast<OME::Management::Role>(entry.role));
            m["quotaLiters"] = entry.quotaLiters;
            m["quotaSold"] = entry.quotaSold;
            m["traits"] = OME::Traits::Summary(entry.traits);
            if (actor) {
                m["withdrawal"] = OME::Withdrawal::Percent(actor);
                m["consentModifier"] = OME::Consent::ChanceModifier(actor);
            }
            if (const auto state = OME::State::Find(entry.formID); state) {
                m["lastMilkedAt"] = state->lastMilkedAt;
            }
            const auto city = OME::Market::FromLocation(
                entry.location.empty() ? "Unknown" : entry.location);
            m["city"] = OME::Market::CityName(city);
            m["priceMultiplier"] = OME::Market::PriceMultiplier(city);
            m["saturation"] = OME::Market::SaturationMultiplier(city, now);
            m["milkTrend"] = OME::Market::DemandTrend(city, true, now);
            m["semenTrend"] = OME::Market::DemandTrend(city, false, now);
            maids.push_back(std::move(m));
        }
        root["managedMaids"] = std::move(maids);

        const auto debugDir = *user / "debug";
        std::error_code ec;
        std::filesystem::create_directories(debugDir, ec);
        if (ec) {
            SKSE::log::warn("OME: cannot create debug directory {}: {}",
                debugDir.string(), ec.message());
            return std::nullopt;
        }

        std::time_t timestamp = std::time(nullptr);
        std::tm     local{};
        localtime_s(&local, &timestamp);
        char stamp[32]{};
        std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local);
        const auto path =
            debugDir / std::format("ome_debug_{}.json", stamp);

        std::ofstream out(path, std::ios::trunc);
        if (!out) {
            SKSE::log::warn("OME: cannot write debug snapshot {}", path.string());
            return std::nullopt;
        }
        out << root.dump(2);
        if (!out.good()) {
            SKSE::log::warn("OME: debug snapshot write failed {}",
                path.string());
            return std::nullopt;
        }

        SKSE::log::info("OME: debug snapshot written to {}", path.string());
        return path;
    }
}

