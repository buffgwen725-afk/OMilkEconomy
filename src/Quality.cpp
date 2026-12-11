// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Quality.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Locale.h"
#include "OME/Management.h"
#include "OME/NpcTree.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace
{
    [[nodiscard]] double litersFromUnits(double a_units)
    {
        const auto unitsPerLiter =
            static_cast<double>((std::max)(1, OME::Config::Get().production.unitsPerLiter));
        return (std::max)(0.0, a_units) / unitsPerLiter;
    }
}

namespace OME::Quality
{
    Info ForLiters(double a_liters)
    {
        Info info;
        info.liters = (std::max)(0.0, a_liters);
        const auto& cfg = Config::Get().quality;

        // MCM sliders can temporarily leave the thresholds unsorted; sort a
        // tiny local copy so tier selection is always monotonic.
        auto thresholds = cfg.tierLiters;
        std::sort(thresholds.begin(), thresholds.end());

        std::uint32_t tier = 0;
        for (std::size_t i = 0; i < thresholds.size(); ++i) {
            if (info.liters >= static_cast<double>(thresholds[i])) {
                tier = static_cast<std::uint32_t>(i + 1);
            }
        }
        info.tier = static_cast<Tier>(tier);
        info.multiplier = (std::clamp)(
            cfg.baseMultiplier + info.liters * cfg.perLiter,
            0.1,
            (std::max)(cfg.baseMultiplier, cfg.maxMultiplier));
        return info;
    }

    Info ForMilk(const State::ActorState& a_state)
    {
        auto info = ForLiters(litersFromUnits(a_state.totalProducedUnits));
        info.multiplier = (std::clamp)(
            info.multiplier * Traits::QualityMultiplier(a_state.traits) *
                Traits::NightQualityMultiplier(a_state.traits) *
                Traits::DayQualityMultiplier(a_state.traits) *
                Traits::WeatherQualityMultiplier(a_state.traits) *
                Traits::MoonQualityMultiplier(a_state.traits) *
                Bloodline::LevelQualityMultiplier(
                    Bloodline::MaidLevel(a_state,
                        Bloodline::NodeSex::Female)) *
                Bloodline::MilkQualityMultiplier(
                    a_state.bloodlinePath, a_state.bloodlineRanks) *
                NpcTree::MilkQualityMultiplier(a_state) *
                Management::RoleQualityMultiplier(a_state),
            0.1, 2.0);
        return info;
    }

    Info ForSemen(const State::ActorState& a_state)
    {
        auto info = ForLiters(litersFromUnits(a_state.totalSemenProducedUnits));
        info.multiplier = (std::clamp)(
            info.multiplier * Traits::QualityMultiplier(a_state.traits) *
                Traits::NightQualityMultiplier(a_state.traits) *
                Traits::DayQualityMultiplier(a_state.traits) *
                Traits::WeatherQualityMultiplier(a_state.traits) *
                Traits::MoonQualityMultiplier(a_state.traits) *
                Bloodline::LevelQualityMultiplier(
                    Bloodline::MaidLevel(a_state,
                        Bloodline::NodeSex::Male),
                    true) *
                Bloodline::SemenQualityMultiplier(
                    a_state.bloodlinePath, a_state.bloodlineMaleRanks) *
                NpcTree::SemenQualityMultiplier(a_state) *
                Management::RoleQualityMultiplier(a_state),
            0.1, 2.0);
        return info;
    }

    Info ForActor(RE::Actor* a_actor, Fluid a_fluid)
    {
        const bool milkLike = a_fluid == Fluid::Milk || a_fluid == Fluid::FutanariMilk;
        const bool semenLike = a_fluid == Fluid::Semen || a_fluid == Fluid::FutanariSemen;
        if (!a_actor || (!milkLike && !semenLike)) {
            return ForLiters(0.0);
        }
        const auto state = State::Find(a_actor->GetFormID());
        if (!state) {
            return ForLiters(0.0);
        }
        return milkLike ? ForMilk(*state) : ForSemen(*state);
    }

    double EffectMultiplier(const Info& a_info)
    {
        return Config::Get().quality.affectsPotency ? a_info.multiplier : 1.0;
    }

    double PriceMultiplier(const Info& a_info)
    {
        return Config::Get().quality.affectsPrice ? a_info.multiplier : 1.0;
    }

    std::uint32_t TierIndex(Tier a_tier) noexcept
    {
        return static_cast<std::uint32_t>(a_tier);
    }

    std::string_view TierKey(Tier a_tier) noexcept
    {
        static constexpr std::array<std::string_view, 5> keys{
            "veryLow", "low", "medium", "high", "perfect"
        };
        const auto index = static_cast<std::size_t>(a_tier);
        return index < keys.size() ? keys[index] : keys.front();
    }

    std::string TierLabel(Tier a_tier)
    {
        return Locale::Get(std::format("quality.{}", TierIndex(a_tier)));
    }
}
