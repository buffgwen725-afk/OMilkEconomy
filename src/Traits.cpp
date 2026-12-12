// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Traits.h"

#include "OME/Features.h"

#include <RE/C/Calendar.h>
#include <RE/S/Sky.h>
#include <RE/T/TESWeather.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <optional>
#include <random>

namespace
{
    // Trait masks are stable for long periods, but the production/quality
    // helpers are called several times per actor per tick. A tiny direct-mapped
    // cache removes the repeated branch chains without storing per-actor data.
    template <class Tag, class T>
    class MaskCache
    {
    public:
        [[nodiscard]] std::optional<T> Get(std::uint64_t a_mask) const
        {
            const auto& entry = entries_[a_mask % entries_.size()];
            if (entry.valid && entry.mask == a_mask) {
                return entry.value;
            }
            return std::nullopt;
        }

        void Put(std::uint64_t a_mask, T a_value)
        {
            auto& entry = entries_[a_mask % entries_.size()];
            entry.mask = a_mask;
            entry.value = a_value;
            entry.valid = true;
        }

    private:
        struct Entry
        {
            std::uint64_t mask{ 0 };
            T             value{};
            bool          valid{ false };
        };
        std::array<Entry, 64> entries_{};
    };

    struct GeneralProductionTag;
    struct QualityTag;
    struct ShareTag;
    struct AddictionGainTag;
    struct AddictionDecayTag;
    struct PregnancyTag;
    struct SalePriceTag;
    struct PurchaseChanceTag;
    struct ConsentTag;
    struct ExtractionTag;
    struct MilkingChanceTag;
    struct MilkWeightTag;
    struct SaleChanceTag;

    constexpr std::array<OME::Traits::Info, OME::Traits::kTraitCount> kTraits{ {
        { OME::Traits::kAbundant, "Abundant",
            "+25% milk and semen production, +10% milk weight.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Production, 30 },
        { OME::Traits::kSweet, "Sweet",
            "+20% milk and semen quality, +5 consent.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Production, 25 },
        { OME::Traits::kFragile, "Fragile",
            "-15% production, +30% quality, +10 milking chance.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Production, 20 },
        { OME::Traits::kCharismatic, "Charismatic",
            "+10 sale-share points, +5 consent.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Social, 12 },
        { OME::Traits::kVolatile, "Volatile",
            "+40% production, -15% quality, +10% addiction gain.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Production, 8 },
        { OME::Traits::kPrized, "Prized",
            "-20% production, +45% quality, +10% sale price.",
            OME::Traits::Rarity::Epic, OME::Traits::Origin::Production, 5 },
        { OME::Traits::kWideBorn, "Wide-Born",
            "Hips, glutes and thighs grow 35% larger; +5% milk production.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Genetic, 18 },
        { OME::Traits::kFullBosomed, "Full-Bosomed",
            "Breasts grow 35% larger; +5% milk production, +10% milk quality.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Genetic, 16 },
        { OME::Traits::kHyperlactation, "Hyperlactation",
            "Breasts grow 50% larger; +25% milk production.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Mutation, 7 },
        { OME::Traits::kFutaBloom, "Futa Bloom",
            "Turns a female character futa (applies the default TNG addon, "
            "or the resolved TRX addon): penis and testicles grow 70% larger, "
            "breasts and hips 15% larger; +30% semen production, +10% milk "
            "production and +10% quality.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Mutation, 6 },
        { OME::Traits::kBroodmother, "Broodmother",
            "Belly and waist grow 45% larger, hips 15%; +15% pregnancy "
            "production, +10% milk production and +5% quality.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Genetic, 8 },
        { OME::Traits::kChimeric, "Chimeric",
            "All body morphs grow 25% more; +10% production and quality.",
            OME::Traits::Rarity::Epic, OME::Traits::Origin::Mutation, 3 },
        { OME::Traits::kTitanBlood, "Titan Blood",
            "All body morphs grow 50% more; +20% production, -15% quality.",
            OME::Traits::Rarity::Epic, OME::Traits::Origin::Mutation, 2 },
        { OME::Traits::kPetite, "Petite",
            "All body morphs grow 25% less; +20% quality.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Genetic, 14 },

        // Racial traits. They are eligible only for the matching race but are
        // not forced: a high weight makes them likely without guaranteeing it.
        { OME::Traits::kNordFrost, "Frost-Blooded",
            "+10% production, +5% quality, -10% milk weight; "
            "+10% quality in rain or snow.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Nord },
        { OME::Traits::kImperialCivic, "Civic Grace",
            "+5 sale-share points, +5% quality, +5% sale price; "
            "+5% production by day.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Imperial },
        { OME::Traits::kBretonWyrd, "Wyrd-Blooded",
            "+15% quality, -5% production, +10% addiction decay; "
            "+5% quality at night.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Breton },
        { OME::Traits::kRedguardDesert, "Desert Endurance",
            "+10% production, +5% quality; +10% production in clear weather.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Redguard },
        { OME::Traits::kAltmerAurelian, "Aurelian",
            "+15% quality, -5% production, +5% sale price; "
            "+5% quality by day.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Altmer },
        { OME::Traits::kBosmerWild, "Wild Communion",
            "+10% production, +5 sale-share points, +10 milking chance; "
            "+5% quality in clear weather.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Bosmer },
        { OME::Traits::kDunmerAsh, "Ashborn",
            "+10% quality, +5% production; +10% production in cloudy weather.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Dunmer },
        { OME::Traits::kOrcStronghold, "Stronghold Stock",
            "+15% production, -5% quality; arms and muscle grow 10% more; "
            "+5% production in rain or snow.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Orsimer },
        { OME::Traits::kKhajiitMoon, "Moon-Sugar Blood",
            "+10% quality, +5 sale-share points, +10 consent; "
            "+10% quality on full moons.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Khajiit },
        { OME::Traits::kArgonianHist, "Hist-Blooded",
            "+10% production, +5% quality, +10% addiction decay; "
            "+10% quality in rain.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Racial, 45,
            OME::Bloodline::Race::Argonian },

        // Bloodline traits. The first trait pick is guaranteed for a matching
        // vampire/werewolf; the specific trait is still weighted.
        { OME::Traits::kVampireSanguine, "Sanguine",
            "+25% quality, -10% production, +10% addiction gain; +10% quality at night.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Bloodline, 30,
            OME::Bloodline::Race::None, OME::Bloodline::Kind::Vampire },
        { OME::Traits::kVampireNightborn, "Nightborn",
            "+10% production, +10 sale-share points, +5 consent; "
            "+10% production at night, +5% on full moons.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Bloodline, 25,
            OME::Bloodline::Race::None, OME::Bloodline::Kind::Vampire },
        { OME::Traits::kVampireHemophagic, "Hemophagic",
            "+30% quality, +15 sale-share points, -15% production, "
            "+10% addiction gain.",
            OME::Traits::Rarity::Epic, OME::Traits::Origin::Bloodline, 12,
            OME::Bloodline::Race::None, OME::Bloodline::Kind::Vampire },
        { OME::Traits::kWerewolfLupine, "Lupine",
            "+25% production, -10% quality, +10 milking chance; +10% production at night.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Bloodline, 30,
            OME::Bloodline::Race::None, OME::Bloodline::Kind::Werewolf },
        { OME::Traits::kWerewolfMoonTouched, "Moon-Touched",
            "+15% quality, +10 sale-share points, +10% addiction decay; "
            "+10% quality at night and +10% on full moons.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Bloodline, 25,
            OME::Bloodline::Race::None, OME::Bloodline::Kind::Werewolf },
        { OME::Traits::kWerewolfFeral, "Feral",
            "+20% production, -5% quality; arms, muscle, glutes and thighs "
            "grow 10-15% more.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Bloodline, 18,
            OME::Bloodline::Race::None, OME::Bloodline::Kind::Werewolf },

        // 64-bit expansion: addiction/withdrawal, body, pregnancy and social.
        { OME::Traits::kMilkbound, "Milkbound",
            "+25% addiction gain, -15% addiction decay, +10% production.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Mutation, 16 },
        { OME::Traits::kCraving, "Craving",
            "+30% withdrawal penalties, +15% production, +10% addiction gain.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Mutation, 9 },
        { OME::Traits::kSteady, "Steady",
            "-25% addiction gain, +25% addiction decay, -5% production.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Production, 18 },
        { OME::Traits::kPearShape, "Pear-Shaped",
            "Glutes, thighs and hips grow 25% larger; breasts 10% smaller; "
            "+10% pregnancy production.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Genetic, 16 },
        { OME::Traits::kHourglass, "Hourglass",
            "Breasts and hips grow 20% larger; waist 15% smaller; +10 consent.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Genetic, 9 },
        { OME::Traits::kSoftBelly, "Soft-Bellied",
            "Belly and waist grow 20% larger; +15% pregnancy production, "
            "+5% quality.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Genetic, 14 },
        { OME::Traits::kAmazonian, "Amazonian",
            "Arms and muscle grow 25% larger; breasts 10% smaller; +10% production.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Genetic, 8 },
        { OME::Traits::kMilky, "Milky",
            "Breasts grow 30% larger; +15% milk production.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Mutation, 8 },
        { OME::Traits::kFertile, "Fertile",
            "+15% pregnancy production.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Genetic, 14 },
        { OME::Traits::kBrood, "Brood",
            "+25% pregnancy production, +10% milk production.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Genetic, 8 },
        { OME::Traits::kSilverTongue, "Silver Tongue",
            "+15% sale price.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Social, 14 },
        { OME::Traits::kHaggler, "Haggler",
            "+15 purchase chance points.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Social, 8 },
        { OME::Traits::kRenowned, "Renowned",
            "+10 sale-share points, +10% sale price, +5 consent.",
            OME::Traits::Rarity::Epic, OME::Traits::Origin::Social, 4 },
        { OME::Traits::kDiscreet, "Discreet",
            "+15 consent, -10% addiction gain.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Social, 12 },
        { OME::Traits::kTease, "Tease",
            "+20 consent, +10 purchase chance, -5 sale-share points.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Social, 6 },
        { OME::Traits::kResilient, "Resilient",
            "-30% withdrawal penalties, +5% production.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Production, 8 },
        { OME::Traits::kFreeflow, "Freeflow",
            "+15% extracted units, +10 milking chance.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Production, 8 },
        { OME::Traits::kEnduring, "Enduring",
            "-15% milk weight, +10% quality.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Production, 12 },
        { OME::Traits::kLacadict, "Lacadict",
            "+15% quality, +10% addiction gain.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Mutation, 7 },
        { OME::Traits::kClean, "Clean",
            "-15% addiction gain, +10 consent.",
            OME::Traits::Rarity::Common, OME::Traits::Origin::Social, 12 },
        { OME::Traits::kTaskmaster, "Taskmaster",
            "+5 sale chance, +5 sale-share points.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Social, 6 },
        { OME::Traits::kNotorious, "Notorious",
            "+15% sale price, -10 consent.",
            OME::Traits::Rarity::Rare, OME::Traits::Origin::Social, 7 },

        // Legendary expansion. These are deliberately weight 1: they are the
        // rarest rolls in the catalog and only one can normally appear.
        { OME::Traits::kWerewolfAlpha, "Alpha",
            "+40% production, +20% quality, +10 milking chance and +10 "
            "sale-share points; arms, muscle, glutes and thighs grow 20% more; "
            "+15% production and quality at night, +10% on full moons.",
            OME::Traits::Rarity::Epic, OME::Traits::Origin::Bloodline, 5,
            OME::Bloodline::Race::None, OME::Bloodline::Kind::Werewolf },
        { OME::Traits::kLegendaryMilkGoddess, "Milk Goddess",
            "+50% general production and +50% milk production, +60% quality, "
            "+25 consent, +15 sale-share points; breasts, hips and glutes grow "
            "50% more and dense milk weighs 50% more.",
            OME::Traits::Rarity::Legendary, OME::Traits::Origin::Mutation, 1 },
        { OME::Traits::kLegendaryVoid, "Void-Touched",
            "+50% production and +40% quality; +100% production and quality "
            "at night but -25% by day; +50% addiction gain and withdrawal "
            "severity; waist 15% smaller, belly 15% larger.",
            OME::Traits::Rarity::Legendary, OME::Traits::Origin::Mutation, 1 },
        { OME::Traits::kLegendaryBrood, "World-Mother",
            "+100% pregnancy production, +50% milk production, +30% quality, "
            "+20 consent; belly, hips and breasts grow 50% more.",
            OME::Traits::Rarity::Legendary, OME::Traits::Origin::Genetic, 1 },
        { OME::Traits::kLegendaryUnbound, "Fate-Breaker",
            "-50% addiction gain, -50% withdrawal severity and +50% "
            "addiction decay; +25 consent, +25 purchase chance and +15 "
            "sale-share points.",
            OME::Traits::Rarity::Legendary, OME::Traits::Origin::Social, 1 },
        { OME::Traits::kLegendarySeed, "Seed Sovereign",
            "Requires futa: +100% semen production, +50% quality, +15 "
            "sale-share points; penis and testicles grow 100% more, breasts "
            "and hips 25% more.",
            OME::Traits::Rarity::Legendary, OME::Traits::Origin::Mutation, 1 },
    } };

    [[nodiscard]] double GeneralProduction(std::uint64_t a_traits)
    {
        static thread_local MaskCache<GeneralProductionTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = 1.0;
        if ((a_traits & OME::Traits::kAbundant) != 0) {
            multiplier += 0.25;
        }
        if ((a_traits & OME::Traits::kFragile) != 0) {
            multiplier -= 0.15;
        }
        if ((a_traits & OME::Traits::kVolatile) != 0) {
            multiplier += 0.40;
        }
        if ((a_traits & OME::Traits::kPrized) != 0) {
            multiplier -= 0.20;
        }
        if ((a_traits & OME::Traits::kChimeric) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & OME::Traits::kTitanBlood) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & OME::Traits::kCraving) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & OME::Traits::kAmazonian) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & OME::Traits::kResilient) != 0) {
            multiplier += 0.05;
        }

        if ((a_traits & OME::Traits::kNordFrost) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & OME::Traits::kBretonWyrd) != 0) {
            multiplier -= 0.05;
        }
        if ((a_traits & OME::Traits::kRedguardDesert) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & OME::Traits::kAltmerAurelian) != 0) {
            multiplier -= 0.05;
        }
        if ((a_traits & OME::Traits::kBosmerWild) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & OME::Traits::kDunmerAsh) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & OME::Traits::kOrcStronghold) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & OME::Traits::kArgonianHist) != 0) {
            multiplier += 0.10;
        }

        if ((a_traits & OME::Traits::kVampireSanguine) != 0) {
            multiplier -= 0.10;
        }
        if ((a_traits & OME::Traits::kVampireNightborn) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & OME::Traits::kVampireHemophagic) != 0) {
            multiplier -= 0.15;
        }
        if ((a_traits & OME::Traits::kWerewolfLupine) != 0) {
            multiplier += 0.25;
        }
        if ((a_traits & OME::Traits::kWerewolfFeral) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & OME::Traits::kWerewolfAlpha) != 0) {
            multiplier += 0.40;
        }
        if ((a_traits & OME::Traits::kLegendaryMilkGoddess) != 0) {
            multiplier += 0.50;
        }
        if ((a_traits & OME::Traits::kLegendaryVoid) != 0) {
            multiplier += 0.50;
        }
        if ((a_traits & OME::Traits::kLegendaryBrood) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & OME::Traits::kLegendarySeed) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & OME::Traits::kMilkbound) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & OME::Traits::kSteady) != 0) {
            multiplier -= 0.05;
        }
        if ((a_traits & OME::Traits::kMilkbound) != 0 &&
            (a_traits & OME::Traits::kCraving) != 0) {
            multiplier += 0.05;
        }
        const auto result = (std::clamp)(multiplier, 0.25, 2.0);
        cache.Put(a_traits, result);
        return result;
    }

    void Scale(float& a_value, float a_factor)
    {
        a_value = (std::clamp)(a_value * a_factor, 0.5f, 3.0f);
    }

    [[nodiscard]] bool eligible(const OME::Traits::Info& a_trait,
        const OME::Traits::RollContext& a_context)
    {
        if (a_trait.bloodline == OME::Bloodline::Kind::Vampire &&
            a_context.bloodline != OME::Bloodline::Kind::Vampire) {
            return false;
        }
        if (a_trait.bloodline == OME::Bloodline::Kind::Werewolf &&
            a_context.bloodline != OME::Bloodline::Kind::Werewolf) {
            return false;
        }
        if (a_trait.race != OME::Bloodline::Race::None &&
            a_trait.race != a_context.race) {
            return false;
        }
        // Futa Bloom is the conversion trait: only a non-futa female can
        // roll it, and Seed Sovereign only makes sense once she is futa.
        if (a_trait.bit == OME::Traits::kFutaBloom) {
            return !a_context.male && !a_context.futa;
        }
        if (a_trait.bit == OME::Traits::kLegendarySeed) {
            return a_context.futa;
        }
        if (a_trait.bit == OME::Traits::kLegendaryBrood) {
            return !a_context.male;
        }
        return true;
    }

    [[nodiscard]] bool isBloodlineTrait(const OME::Traits::Info& a_trait)
    {
        return a_trait.bloodline != OME::Bloodline::Kind::Mortal;
    }

    // Context-sensitive weight: body build, personality and identity bias
    // which traits are plausible. This only shapes the odds; every eligible
    // trait can still appear.
    [[nodiscard]] double weightFor(const OME::Traits::Info& a_trait,
        const OME::Traits::RollContext& a_context)
    {
        double weight = static_cast<double>(a_trait.weight);
        if (weight <= 0.0) {
            return 0.0;
        }
        const auto unit = [](float a_value) {
            return static_cast<double>((std::clamp)(a_value, 0.0f, 1.0f));
        };
        const double heavy =
            (std::clamp)((static_cast<double>(a_context.weight) - 0.5) * 2.0,
                -1.0, 1.0);
        const double speech = unit(a_context.speech);
        const double bold = unit(a_context.boldness);
        const double moral = unit(a_context.morality);

        // The protagonist gets a small luck nudge toward the rarest tiers;
        // NPCs keep the raw rarity.
        if (a_trait.rarity == OME::Traits::Rarity::Legendary) {
            weight *= a_context.player ? 2.0 : 1.0;
        } else if (a_trait.rarity == OME::Traits::Rarity::Epic) {
            weight *= a_context.player ? 1.2 : 1.0;
        }

        // Body build: heavier actors favour curves and bellies, lighter
        // actors favour petite/hourglass/athletic shapes.
        switch (a_trait.bit) {
        case OME::Traits::kWideBorn:
        case OME::Traits::kFullBosomed:
        case OME::Traits::kPearShape:
        case OME::Traits::kSoftBelly:
        case OME::Traits::kBroodmother:
        case OME::Traits::kMilky:
        case OME::Traits::kBrood:
            weight *= 1.0 + heavy * 0.75;
            break;
        case OME::Traits::kPetite:
        case OME::Traits::kHourglass:
        case OME::Traits::kAmazonian:
            weight *= 1.0 - heavy * 0.60;
            break;
        default:
            break;
        }

        // Personality: Speech favours social traits, boldness favours
        // dominant/feral ones, morality favours clean/steady ones.
        switch (a_trait.bit) {
        case OME::Traits::kCharismatic:
        case OME::Traits::kSilverTongue:
        case OME::Traits::kHaggler:
        case OME::Traits::kRenowned:
        case OME::Traits::kTaskmaster:
        case OME::Traits::kTease:
            weight *= 0.55 + speech * 0.90;
            break;
        case OME::Traits::kDiscreet:
        case OME::Traits::kSteady:
        case OME::Traits::kClean:
            weight *= 1.45 - bold * 0.90;
            break;
        case OME::Traits::kVolatile:
        case OME::Traits::kAmazonian:
        case OME::Traits::kWerewolfFeral:
        case OME::Traits::kWerewolfAlpha:
            weight *= 0.55 + bold * 0.90;
            break;
        case OME::Traits::kSweet:
        case OME::Traits::kResilient:
            weight *= 0.55 + moral * 0.90;
            break;
        case OME::Traits::kNotorious:
            weight *= (0.55 + bold * 0.90) * (1.45 - moral * 0.90);
            break;
        default:
            break;
        }

        // Male builds lean away from pregnancy/breast traits and toward
        // muscle and feral shapes.
        if (a_context.male) {
            switch (a_trait.bit) {
            case OME::Traits::kBroodmother:
            case OME::Traits::kBrood:
            case OME::Traits::kFertile:
            case OME::Traits::kFullBosomed:
            case OME::Traits::kHyperlactation:
            case OME::Traits::kMilky:
            case OME::Traits::kPearShape:
            case OME::Traits::kHourglass:
            case OME::Traits::kLegendaryMilkGoddess:
                weight *= 0.25;
                break;
            case OME::Traits::kAmazonian:
            case OME::Traits::kTitanBlood:
            case OME::Traits::kChimeric:
            case OME::Traits::kWerewolfFeral:
            case OME::Traits::kWerewolfAlpha:
                weight *= 1.50;
                break;
            default:
                break;
            }
        }

        if (a_trait.bit == OME::Traits::kFutaBloom) {
            // The conversion trait is rare but should show up often enough
            // to be discoverable; the player is the intended test case.
            weight *= a_context.player ? 1.6 : 1.3;
        }
        return (std::max)(0.0, weight);
    }
}

namespace OME::Traits
{
    const std::array<Info, kTraitCount>& All()
    {
        return kTraits;
    }

    std::uint64_t Roll(std::uint32_t a_seed)
    {
        return Roll(a_seed, RollContext{});
    }

    std::uint64_t Roll(std::uint32_t a_seed, const RollContext& a_context)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0;
        }
        std::mt19937 rng(a_seed != 0 ?
                             (a_seed ^ 0x9E3779B9u) :
                             std::random_device{}());
        const int roll = static_cast<int>(rng() % 100);
        const int requestedCount = roll < 50 ? 1 : roll < 85 ? 2 : 3;

        std::array<double, kTraits.size()> weights{};
        int eligibleCount = 0;
        for (std::size_t i = 0; i < kTraits.size(); ++i) {
            if (!eligible(kTraits[i], a_context)) {
                continue;
            }
            weights[i] = weightFor(kTraits[i], a_context);
            if (weights[i] > 0.0) {
                ++eligibleCount;
            }
        }
        const int count = (std::min)(requestedCount, eligibleCount);

        std::uint64_t result = kNone;
        int picked = 0;

        // A vampire/werewolf always gets one bloodline trait. Race traits stay
        // probabilistic; they are only eligible for the matching race.
        if (a_context.bloodline != Bloodline::Kind::Mortal) {
            std::array<double, kTraits.size()> bloodlineWeights{};
            bool hasBloodline = false;
            for (std::size_t i = 0; i < kTraits.size(); ++i) {
                if (eligible(kTraits[i], a_context) &&
                    isBloodlineTrait(kTraits[i])) {
                    bloodlineWeights[i] = weightFor(kTraits[i], a_context);
                    if (bloodlineWeights[i] > 0.0) {
                        hasBloodline = true;
                    }
                }
            }
            if (hasBloodline) {
                std::discrete_distribution<std::size_t> dist(
                    bloodlineWeights.begin(), bloodlineWeights.end());
                const auto index = dist(rng);
                result |= kTraits[index].bit;
                weights[index] = 0.0;
                ++picked;
            }
        }

        while (picked < count) {
            std::discrete_distribution<std::size_t> dist(
                weights.begin(), weights.end());
            const auto index = dist(rng);
            if (weights[index] <= 0.0) {
                break;
            }
            result |= kTraits[index].bit;
            weights[index] = 0.0;
            ++picked;
        }

        return result;
    }

    int Count(std::uint64_t a_traits)
    {
        return OME::Features::SecondaryEnabled() ?
                   std::popcount(a_traits) :
                   0;
    }

    std::string Names(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return {};
        }
        std::string out;
        for (const auto& trait : kTraits) {
            if ((a_traits & trait.bit) == 0) {
                continue;
            }
            if (!out.empty()) {
                out += ", ";
            }
            out += trait.name;
        }
        return out;
    }

    std::string Summary(std::uint64_t a_traits)
    {
        return Names(a_traits);
    }

    std::string RaritySummary(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return {};
        }
        std::string out;
        for (const auto& trait : kTraits) {
            if ((a_traits & trait.bit) == 0) {
                continue;
            }
            if (!out.empty()) {
                out += ", ";
            }
            out += trait.name;
            out += " (";
            out += RarityName(trait.rarity);
            out += ")";
        }
        return out;
    }

    std::string Details(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return {};
        }
        std::string out;
        for (const auto& trait : kTraits) {
            if ((a_traits & trait.bit) == 0) {
                continue;
            }
            if (!out.empty()) {
                out += '\n';
            }
            out += trait.name;
            out += " [";
            out += RarityName(trait.rarity);
            out += ", ";
            out += OriginName(trait.origin);
            out += "]: ";
            out += trait.description;
        }
        return out;
    }

    std::string_view RarityName(Rarity a_rarity)
    {
        switch (a_rarity) {
        case Rarity::Rare:
            return "Rare";
        case Rarity::Epic:
            return "Epic";
        case Rarity::Legendary:
            return "Legendary";
        default:
            return "Common";
        }
    }

    std::string_view OriginName(Origin a_origin)
    {
        switch (a_origin) {
        case Origin::Social:
            return "Social";
        case Origin::Genetic:
            return "Genetic";
        case Origin::Mutation:
            return "Mutation";
        case Origin::Racial:
            return "Racial";
        case Origin::Bloodline:
            return "Bloodline";
        default:
            return "Production";
        }
    }

    MorphBias MorphBiasFor(std::uint64_t a_traits, bool a_futa)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return {};
        }
        MorphBias bias;

        if ((a_traits & kWideBorn) != 0) {
            Scale(bias.glutes, 1.35f);
            Scale(bias.thighs, 1.35f);
            Scale(bias.hips, 1.35f);
        }
        if ((a_traits & kFullBosomed) != 0) {
            Scale(bias.breast, 1.35f);
        }
        if ((a_traits & kHyperlactation) != 0) {
            Scale(bias.breast, 1.50f);
        }
        if (a_futa && (a_traits & kFutaBloom) != 0) {
            Scale(bias.penis, 1.70f);
            Scale(bias.testicles, 1.70f);
            Scale(bias.breast, 1.15f);
            Scale(bias.hips, 1.15f);
        }
        if ((a_traits & kBroodmother) != 0) {
            Scale(bias.belly, 1.45f);
            Scale(bias.waist, 1.45f);
            Scale(bias.hips, 1.15f);
        }
        if ((a_traits & kChimeric) != 0) {
            Scale(bias.breast, 1.25f);
            Scale(bias.glutes, 1.25f);
            Scale(bias.thighs, 1.25f);
            Scale(bias.hips, 1.25f);
            Scale(bias.waist, 1.25f);
            Scale(bias.belly, 1.25f);
            Scale(bias.arms, 1.25f);
            Scale(bias.penis, 1.25f);
            Scale(bias.testicles, 1.25f);
            Scale(bias.muscle, 1.25f);
        }
        if ((a_traits & kTitanBlood) != 0) {
            Scale(bias.breast, 1.50f);
            Scale(bias.glutes, 1.50f);
            Scale(bias.thighs, 1.50f);
            Scale(bias.hips, 1.50f);
            Scale(bias.waist, 1.50f);
            Scale(bias.belly, 1.50f);
            Scale(bias.arms, 1.50f);
            Scale(bias.penis, 1.50f);
            Scale(bias.testicles, 1.50f);
            Scale(bias.muscle, 1.50f);
        }
        if ((a_traits & kPetite) != 0) {
            Scale(bias.breast, 0.75f);
            Scale(bias.glutes, 0.75f);
            Scale(bias.thighs, 0.75f);
            Scale(bias.hips, 0.75f);
            Scale(bias.waist, 0.75f);
            Scale(bias.belly, 0.75f);
            Scale(bias.arms, 0.75f);
            Scale(bias.penis, 0.75f);
            Scale(bias.testicles, 0.75f);
            Scale(bias.muscle, 0.75f);
        }
        if ((a_traits & kOrcStronghold) != 0) {
            Scale(bias.arms, 1.10f);
            Scale(bias.muscle, 1.10f);
        }
        if ((a_traits & kWerewolfFeral) != 0) {
            Scale(bias.arms, 1.15f);
            Scale(bias.muscle, 1.15f);
            Scale(bias.glutes, 1.10f);
            Scale(bias.thighs, 1.10f);
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            Scale(bias.arms, 1.20f);
            Scale(bias.muscle, 1.20f);
            Scale(bias.glutes, 1.20f);
            Scale(bias.thighs, 1.20f);
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            Scale(bias.breast, 1.50f);
            Scale(bias.hips, 1.40f);
            Scale(bias.glutes, 1.30f);
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            Scale(bias.waist, 0.85f);
            Scale(bias.belly, 1.15f);
        }
        if ((a_traits & kLegendaryBrood) != 0) {
            Scale(bias.belly, 1.50f);
            Scale(bias.hips, 1.40f);
            Scale(bias.breast, 1.30f);
            Scale(bias.waist, 1.20f);
        }
        if (a_futa && (a_traits & kLegendarySeed) != 0) {
            Scale(bias.penis, 2.00f);
            Scale(bias.testicles, 2.00f);
            Scale(bias.breast, 1.25f);
            Scale(bias.hips, 1.25f);
        }

        // 64-bit body traits.
        if ((a_traits & kPearShape) != 0) {
            Scale(bias.glutes, 1.25f);
            Scale(bias.thighs, 1.25f);
            Scale(bias.hips, 1.25f);
            Scale(bias.breast, 0.90f);
        }
        if ((a_traits & kHourglass) != 0) {
            Scale(bias.breast, 1.20f);
            Scale(bias.hips, 1.20f);
            Scale(bias.waist, 0.85f);
        }
        if ((a_traits & kSoftBelly) != 0) {
            Scale(bias.belly, 1.20f);
            Scale(bias.waist, 1.20f);
        }
        if ((a_traits & kAmazonian) != 0) {
            Scale(bias.arms, 1.25f);
            Scale(bias.muscle, 1.25f);
            Scale(bias.breast, 0.90f);
        }
        if ((a_traits & kMilky) != 0) {
            Scale(bias.breast, 1.30f);
        }

        return bias;
    }

    double ProductionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        return GeneralProduction(a_traits);
    }

    double MilkProductionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        double multiplier = GeneralProduction(a_traits);
        if ((a_traits & kWideBorn) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kFullBosomed) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kHyperlactation) != 0) {
            multiplier += 0.25;
        }
        if ((a_traits & kBroodmother) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kMilky) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kBrood) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            multiplier += 0.50;
        }
        if ((a_traits & kLegendaryBrood) != 0) {
            multiplier += 0.50;
        }
        return (std::clamp)(multiplier, 0.25, 2.0);
    }

    double SemenProductionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        double multiplier = GeneralProduction(a_traits);
        if ((a_traits & kFutaBloom) != 0) {
            multiplier += 0.30;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kLegendarySeed) != 0) {
            multiplier += 1.00;
        }
        return (std::clamp)(multiplier, 0.25, 2.0);
    }

    double QualityMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        static thread_local MaskCache<QualityTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = 1.0;
        if ((a_traits & kSweet) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & kFragile) != 0) {
            multiplier += 0.30;
        }
        if ((a_traits & kVolatile) != 0) {
            multiplier -= 0.15;
        }
        if ((a_traits & kPrized) != 0) {
            multiplier += 0.45;
        }
        if ((a_traits & kBroodmother) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kChimeric) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kTitanBlood) != 0) {
            multiplier -= 0.15;
        }
        if ((a_traits & kPetite) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & kSoftBelly) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kFullBosomed) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kEnduring) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kLacadict) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kFutaBloom) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            multiplier += 0.60;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier += 0.40;
        }
        if ((a_traits & kLegendaryBrood) != 0) {
            multiplier += 0.30;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kLegendarySeed) != 0) {
            multiplier += 0.50;
        }

        if ((a_traits & kNordFrost) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kImperialCivic) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kBretonWyrd) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kRedguardDesert) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kAltmerAurelian) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kDunmerAsh) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kOrcStronghold) != 0) {
            multiplier -= 0.05;
        }
        if ((a_traits & kKhajiitMoon) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kArgonianHist) != 0) {
            multiplier += 0.05;
        }

        if ((a_traits & kVampireSanguine) != 0) {
            multiplier += 0.25;
        }
        if ((a_traits & kVampireHemophagic) != 0) {
            multiplier += 0.30;
        }
        if ((a_traits & kWerewolfLupine) != 0) {
            multiplier -= 0.10;
        }
        if ((a_traits & kWerewolfMoonTouched) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kWerewolfFeral) != 0) {
            multiplier -= 0.05;
        }
        if ((a_traits & kSteady) != 0 && (a_traits & kClean) != 0) {
            multiplier += 0.05;
        }

        const auto result = (std::clamp)(multiplier, 0.5, 2.0);
        cache.Put(a_traits, result);
        return result;
    }

    double ShareBonus(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0.0;
        }
        static thread_local MaskCache<ShareTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double bonus = 0.0;
        if ((a_traits & kCharismatic) != 0) {
            bonus += 0.10;
        }
        if ((a_traits & kImperialCivic) != 0) {
            bonus += 0.05;
        }
        if ((a_traits & kBosmerWild) != 0) {
            bonus += 0.05;
        }
        if ((a_traits & kKhajiitMoon) != 0) {
            bonus += 0.05;
        }
        if ((a_traits & kVampireNightborn) != 0) {
            bonus += 0.10;
        }
        if ((a_traits & kVampireHemophagic) != 0) {
            bonus += 0.15;
        }
        if ((a_traits & kWerewolfMoonTouched) != 0) {
            bonus += 0.10;
        }
        if ((a_traits & kRenowned) != 0) {
            bonus += 0.10;
        }
        if ((a_traits & kTaskmaster) != 0) {
            bonus += 0.05;
        }
        if ((a_traits & kTease) != 0) {
            bonus -= 0.05;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            bonus += 0.10;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            bonus += 0.15;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            bonus += 0.15;
        }
        if ((a_traits & kLegendarySeed) != 0) {
            bonus += 0.15;
        }
        const auto result = (std::clamp)(bonus, -0.25, 0.50);
        cache.Put(a_traits, result);
        return result;
    }

    std::uint64_t PassiveTraitBit(Bloodline::Passive a_passive)
    {
        switch (a_passive) {
        case Bloodline::Passive::Overflow:
            return kResilient;
        case Bloodline::Passive::DenseChance:
            return kMilky;
        case Bloodline::Passive::MerchantFavor:
            return kSilverTongue;
        case Bloodline::Passive::Extraction:
            return kEnduring;
        default:
            return kNone;
        }
    }

    double AddictionGainMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        static thread_local MaskCache<AddictionGainTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = 1.0;
        if ((a_traits & kMilkbound) != 0) {
            multiplier += 0.25;
        }
        if ((a_traits & kVolatile) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kSteady) != 0) {
            multiplier -= 0.25;
        }
        if ((a_traits & kCraving) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kLacadict) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kClean) != 0) {
            multiplier -= 0.15;
        }
        if ((a_traits & kDiscreet) != 0) {
            multiplier -= 0.10;
        }
        if ((a_traits & kVampireSanguine) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kVampireHemophagic) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier += 0.50;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            multiplier -= 0.50;
        }
        const auto result = (std::clamp)(multiplier, 0.50, 2.0);
        cache.Put(a_traits, result);
        return result;
    }

    double AddictionDecayMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        static thread_local MaskCache<AddictionDecayTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = 1.0;
        if ((a_traits & kMilkbound) != 0) {
            multiplier -= 0.15;
        }
        if ((a_traits & kSteady) != 0) {
            multiplier += 0.25;
        }
        if ((a_traits & kBretonWyrd) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kArgonianHist) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfMoonTouched) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            multiplier += 0.50;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier -= 0.25;
        }
        const auto result = (std::clamp)(multiplier, 0.50, 2.0);
        cache.Put(a_traits, result);
        return result;
    }

    double WithdrawalSeverityMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        double multiplier = 1.0;
        if ((a_traits & kCraving) != 0) {
            multiplier += 0.30;
        }
        if ((a_traits & kResilient) != 0) {
            multiplier -= 0.30;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier += 0.50;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            multiplier -= 0.50;
        }
        return (std::clamp)(multiplier, 0.50, 2.0);
    }

    double PregnancyMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        static thread_local MaskCache<PregnancyTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = 1.0;
        if ((a_traits & kFertile) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kBrood) != 0) {
            multiplier += 0.25;
        }
        if ((a_traits & kPearShape) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kSoftBelly) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kBroodmother) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kLegendaryBrood) != 0) {
            multiplier += 1.00;
        }
        const auto result = (std::clamp)(multiplier, 0.50, 2.0);
        cache.Put(a_traits, result);
        return result;
    }

    double SalePriceMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        static thread_local MaskCache<SalePriceTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = 1.0;
        if ((a_traits & kSilverTongue) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kRenowned) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kPrized) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kNotorious) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kImperialCivic) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kAltmerAurelian) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            multiplier += 0.20;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            multiplier += 0.10;
        }
        const auto result = (std::clamp)(multiplier, 0.50, 2.0);
        cache.Put(a_traits, result);
        return result;
    }

    double PurchaseChanceBonus(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0.0;
        }
        static thread_local MaskCache<PurchaseChanceTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double bonus = 0.0;
        if ((a_traits & kHaggler) != 0) {
            bonus += 15.0;
        }
        if ((a_traits & kTease) != 0) {
            bonus += 10.0;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            bonus += 25.0;
        }
        const auto result = (std::clamp)(bonus, -25.0, 50.0);
        cache.Put(a_traits, result);
        return result;
    }

    double ConsentBonus(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0.0;
        }
        static thread_local MaskCache<ConsentTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double bonus = 0.0;
        if ((a_traits & kDiscreet) != 0) {
            bonus += 15.0;
        }
        if ((a_traits & kTease) != 0) {
            bonus += 20.0;
        }
        if ((a_traits & kSweet) != 0) {
            bonus += 5.0;
        }
        if ((a_traits & kCharismatic) != 0) {
            bonus += 5.0;
        }
        if ((a_traits & kRenowned) != 0) {
            bonus += 5.0;
        }
        if ((a_traits & kKhajiitMoon) != 0) {
            bonus += 10.0;
        }
        if ((a_traits & kClean) != 0) {
            bonus += 10.0;
        }
        if ((a_traits & kHourglass) != 0) {
            bonus += 10.0;
        }
        if ((a_traits & kNotorious) != 0) {
            bonus -= 10.0;
        }
        if ((a_traits & kVampireNightborn) != 0) {
            bonus += 5.0;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            bonus += 25.0;
        }
        if ((a_traits & kLegendaryBrood) != 0) {
            bonus += 20.0;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            bonus += 25.0;
        }
        const auto result = (std::clamp)(bonus, -25.0, 50.0);
        cache.Put(a_traits, result);
        return result;
    }

    double ExtractionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        static thread_local MaskCache<ExtractionTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = (a_traits & kFreeflow) != 0 ? 1.15 : 1.0;
        if ((a_traits & kFreeflow) != 0 && (a_traits & kEnduring) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            multiplier += 0.50;
        }
        if ((a_traits & kLegendarySeed) != 0) {
            multiplier += 0.50;
        }
        multiplier = (std::clamp)(multiplier, 1.0, 2.0);
        cache.Put(a_traits, multiplier);
        return multiplier;
    }

    int MilkingChanceBonus(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0;
        }
        static thread_local MaskCache<MilkingChanceTag, int> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        int bonus = 0;
        if ((a_traits & kFreeflow) != 0) {
            bonus += 10;
        }
        if ((a_traits & kFragile) != 0) {
            bonus += 10;
        }
        if ((a_traits & kBosmerWild) != 0) {
            bonus += 10;
        }
        if ((a_traits & kWerewolfLupine) != 0) {
            bonus += 10;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            bonus += 10;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            bonus += 20;
        }
        const auto result = (std::clamp)(bonus, 0, 30);
        cache.Put(a_traits, result);
        return result;
    }

    double MilkWeightMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        static thread_local MaskCache<MilkWeightTag, double> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        double multiplier = 1.0;
        if ((a_traits & kAbundant) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kEnduring) != 0) {
            multiplier -= 0.15;
        }
        if ((a_traits & kNordFrost) != 0) {
            multiplier -= 0.10;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            multiplier += 0.50;
        }
        const auto result = (std::clamp)(multiplier, 0.50, 1.50);
        cache.Put(a_traits, result);
        return result;
    }

    int SaleChanceBonus(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 0;
        }
        static thread_local MaskCache<SaleChanceTag, int> cache;
        if (const auto cached = cache.Get(a_traits)) {
            return *cached;
        }
        int bonus = 0;
        if ((a_traits & kTaskmaster) != 0) {
            bonus += 5;
        }
        if ((a_traits & kLegendaryMilkGoddess) != 0) {
            bonus += 10;
        }
        if ((a_traits & kLegendaryUnbound) != 0) {
            bonus += 10;
        }
        bonus = (std::clamp)(bonus, 0, 20);
        cache.Put(a_traits, bonus);
        return bonus;
    }

    namespace
    {
        struct EnvironmentState
        {
            bool night{ false };
            bool day{ true };
            bool rain{ false };
            bool snow{ false };
            bool clear{ false };
            bool cloudy{ false };
            bool fullMoon{ false };
        };

        // Time/weather/moon are shared by every actor in a tick. Refresh the
        // snapshot at most twice per second instead of querying Sky/Calendar
        // once per actor and per condition.
        [[nodiscard]] const EnvironmentState& currentEnvironment()
        {
            static thread_local EnvironmentState state{};
            static thread_local std::chrono::steady_clock::time_point until{};
            const auto now = std::chrono::steady_clock::now();
            if (now < until) {
                return state;
            }

            const auto* calendar = RE::Calendar::GetSingleton();
            const auto* sky = RE::Sky::GetSingleton();
            const auto* weather = sky ? sky->currentWeather : nullptr;

            state = {};
            if (calendar) {
                const auto hour = calendar->GetHour();
                state.night = hour < 6.0f || hour >= 20.0f;
                state.day = !state.night;
                auto day = static_cast<double>(calendar->GetDay()) - 1.0;
                day = std::fmod(day, 30.0);
                if (day < 0.0) {
                    day += 30.0;
                }
                state.fullMoon =
                    static_cast<int>(day / 30.0 * 8.0) % 8 == 0;
            }
            if (weather) {
                const auto flags = weather->data.flags;
                state.rain = flags.any(RE::TESWeather::WeatherDataFlag::kRainy);
                state.snow = flags.any(RE::TESWeather::WeatherDataFlag::kSnow);
                state.cloudy =
                    flags.any(RE::TESWeather::WeatherDataFlag::kCloudy) &&
                    !state.rain && !state.snow;
                state.clear = !state.rain && !state.snow && !state.cloudy;
            }

            until = now + std::chrono::milliseconds(500);
            return state;
        }
    }

    bool IsNight()
    {
        return currentEnvironment().night;
    }

    bool IsDay()
    {
        return currentEnvironment().day;
    }

    bool IsRaining()
    {
        return currentEnvironment().rain;
    }

    bool IsSnowing()
    {
        return currentEnvironment().snow;
    }

    bool IsClearWeather()
    {
        return currentEnvironment().clear;
    }

    bool IsCloudyWeather()
    {
        return currentEnvironment().cloudy;
    }

    bool IsFullMoon()
    {
        return currentEnvironment().fullMoon;
    }

    double NightProductionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled() || !IsNight()) {
            return 1.0;
        }
        double multiplier = 1.0;
        if ((a_traits & kVampireNightborn) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfLupine) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier += 1.00;
        }
        return multiplier;
    }

    double NightQualityMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled() || !IsNight()) {
            return 1.0;
        }
        double multiplier = 1.0;
        if ((a_traits & kVampireSanguine) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfMoonTouched) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kBretonWyrd) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            multiplier += 0.15;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier += 1.00;
        }
        return multiplier;
    }

    double DayProductionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled() || !IsDay()) {
            return 1.0;
        }
        double multiplier = 1.0;
        if ((a_traits & kImperialCivic) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier -= 0.25;
        }
        return multiplier;
    }

    double DayQualityMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled() || !IsDay()) {
            return 1.0;
        }
        double multiplier = 1.0;
        if ((a_traits & kAltmerAurelian) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kLegendaryVoid) != 0) {
            multiplier -= 0.25;
        }
        return multiplier;
    }

    double WeatherProductionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        const bool rain = IsRaining();
        const bool snow = IsSnowing();
        double multiplier = 1.0;
        if ((rain || snow) && (a_traits & kOrcStronghold) != 0) {
            multiplier += 0.05;
        }
        if (IsClearWeather() && (a_traits & kRedguardDesert) != 0) {
            multiplier += 0.10;
        }
        if (IsCloudyWeather() && (a_traits & kDunmerAsh) != 0) {
            multiplier += 0.10;
        }
        return multiplier;
    }

    double WeatherQualityMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled()) {
            return 1.0;
        }
        const bool rain = IsRaining();
        const bool snow = IsSnowing();
        double multiplier = 1.0;
        if ((rain || snow) && (a_traits & kNordFrost) != 0) {
            multiplier += 0.10;
        }
        if (rain && (a_traits & kArgonianHist) != 0) {
            multiplier += 0.10;
        }
        if (IsClearWeather() && (a_traits & kBosmerWild) != 0) {
            multiplier += 0.05;
        }
        return multiplier;
    }

    double MoonProductionMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled() || !IsFullMoon()) {
            return 1.0;
        }
        double multiplier = 1.0;
        if ((a_traits & kVampireNightborn) != 0) {
            multiplier += 0.05;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            multiplier += 0.10;
        }
        return multiplier;
    }

    double MoonQualityMultiplier(std::uint64_t a_traits)
    {
        if (!OME::Features::SecondaryEnabled() || !IsFullMoon()) {
            return 1.0;
        }
        double multiplier = 1.0;
        if ((a_traits & kKhajiitMoon) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfMoonTouched) != 0) {
            multiplier += 0.10;
        }
        if ((a_traits & kWerewolfAlpha) != 0) {
            multiplier += 0.10;
        }
        return multiplier;
    }
}
