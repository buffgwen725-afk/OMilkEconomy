// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Bloodline.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace OME::Traits
{
    enum Bit : std::uint64_t
    {
        kNone = 0,
        kAbundant = 1ull << 0,
        kSweet = 1ull << 1,
        kFragile = 1ull << 2,
        kCharismatic = 1ull << 3,
        kVolatile = 1ull << 4,
        kPrized = 1ull << 5,
        kWideBorn = 1ull << 6,
        kFullBosomed = 1ull << 7,
        kHyperlactation = 1ull << 8,
        kFutaBloom = 1ull << 9,
        kBroodmother = 1ull << 10,
        kChimeric = 1ull << 11,
        kTitanBlood = 1ull << 12,
        kPetite = 1ull << 13,
        kNordFrost = 1ull << 14,
        kImperialCivic = 1ull << 15,
        kBretonWyrd = 1ull << 16,
        kRedguardDesert = 1ull << 17,
        kAltmerAurelian = 1ull << 18,
        kBosmerWild = 1ull << 19,
        kDunmerAsh = 1ull << 20,
        kOrcStronghold = 1ull << 21,
        kKhajiitMoon = 1ull << 22,
        kArgonianHist = 1ull << 23,
        kVampireSanguine = 1ull << 24,
        kVampireNightborn = 1ull << 25,
        kVampireHemophagic = 1ull << 26,
        kWerewolfLupine = 1ull << 27,
        kWerewolfMoonTouched = 1ull << 28,
        kWerewolfFeral = 1ull << 29,
        // 64-bit expansion: addiction, body, pregnancy, sales/social.
        kMilkbound = 1ull << 30,
        kCraving = 1ull << 31,
        kSteady = 1ull << 32,
        kPearShape = 1ull << 33,
        kHourglass = 1ull << 34,
        kSoftBelly = 1ull << 35,
        kAmazonian = 1ull << 36,
        kMilky = 1ull << 37,
        kFertile = 1ull << 38,
        kBrood = 1ull << 39,
        kSilverTongue = 1ull << 40,
        kHaggler = 1ull << 41,
        kRenowned = 1ull << 42,
        kDiscreet = 1ull << 43,
        kTease = 1ull << 44,
        kResilient = 1ull << 45,
        // Second expansion: extraction, weight, addiction and social levers.
        kFreeflow = 1ull << 46,
        kEnduring = 1ull << 47,
        kLacadict = 1ull << 48,
        kClean = 1ull << 49,
        kTaskmaster = 1ull << 50,
        kNotorious = 1ull << 51,
        // Legendary expansion. Futa Bloom is now the trait that turns a
        // female actor futa, so it is no longer merely latent.
        kWerewolfAlpha = 1ull << 52,
        kLegendaryMilkGoddess = 1ull << 53,
        kLegendaryVoid = 1ull << 54,
        kLegendaryBrood = 1ull << 55,
        kLegendaryUnbound = 1ull << 56,
        kLegendarySeed = 1ull << 57,
    };

    inline constexpr std::size_t kTraitCount = 58;

    enum class Rarity : std::uint8_t
    {
        Common = 0,
        Rare,
        Epic,
        Legendary
    };

    // Where a trait comes from. Physique and mutation traits are the ones
    // that change the OME morph layers; production traits only change the
    // numbers. The label is exposed in the MCM/status tooling.
    enum class Origin : std::uint8_t
    {
        Production = 0,
        Social,
        Genetic,
        Mutation,
        Racial,
        Bloodline
    };

    struct Info
    {
        std::uint64_t bit;
        const char*   name;
        const char*   description;
        Rarity        rarity;
        Origin        origin;
        int           weight;
        // Race::None means any race. Kind::Mortal means any bloodline; the
        // vampire/werewolf values restrict the trait to that NPC type.
        Bloodline::Race race{ Bloodline::Race::None };
        Bloodline::Kind bloodline{ Bloodline::Kind::Mortal };
    };

    struct RollContext
    {
        Bloodline::Kind bloodline{ Bloodline::Kind::Mortal };
        Bloodline::Race race{ Bloodline::Race::None };
        // The roll is shaped by who the actor is, not only by race and
        // bloodline. These are normalised 0..1 from live actor data:
        // TESNPC weight, Speech, Aggression+Confidence (boldness) and
        // Morality+Assistance (warmth). The player gets a small luck bonus
        // toward the rarest tiers.
        bool  player{ false };
        bool  male{ false };
        bool  futa{ false };
        float weight{ 0.5f };
        float speech{ 0.5f };
        float boldness{ 0.5f };
        float morality{ 0.5f };
    };

    [[nodiscard]] const std::array<Info, kTraitCount>& All();

    // Deterministic 1-3 unique traits for a newly converted NPC. Seed with the
    // actor FormID so a save without traits can be filled consistently. When
    // the actor is a vampire/werewolf, the first pick is guaranteed to be one
    // of its bloodline traits; racial traits remain probabilistic.
    [[nodiscard]] std::uint64_t Roll(std::uint32_t a_seed);
    [[nodiscard]] std::uint64_t Roll(std::uint32_t a_seed,
        const RollContext& a_context);

    [[nodiscard]] int         Count(std::uint64_t a_traits);
    [[nodiscard]] std::string Names(std::uint64_t a_traits);
    [[nodiscard]] std::string Summary(std::uint64_t a_traits);
    [[nodiscard]] std::string RaritySummary(std::uint64_t a_traits);
    [[nodiscard]] std::string Details(std::uint64_t a_traits);
    [[nodiscard]] std::string_view RarityName(Rarity a_rarity);
    [[nodiscard]] std::string_view OriginName(Origin a_origin);

    // Genetic/mutation body bias for the OME morph layer. All values are
    // multipliers around 1.0. Futa Bloom is latent unless a_futa is true.
    struct MorphBias
    {
        float breast{ 1.0f };
        float glutes{ 1.0f };
        float thighs{ 1.0f };
        float hips{ 1.0f };
        float waist{ 1.0f };
        float belly{ 1.0f };
        float arms{ 1.0f };
        float penis{ 1.0f };
        float testicles{ 1.0f };
        float muscle{ 1.0f };  // male/himbo chest, back and traps
    };

    [[nodiscard]] MorphBias MorphBiasFor(std::uint64_t a_traits,
        bool a_futa = false);

    // Trait effects. Additive within each category and clamped.
    [[nodiscard]] double ProductionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double MilkProductionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double SemenProductionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double QualityMultiplier(std::uint64_t a_traits);
    // Added directly to the player's sale-share fraction (0.0-1.0).
    [[nodiscard]] double ShareBonus(std::uint64_t a_traits);

    // Capstone passives grant one of the 64-bit social/body traits.
    [[nodiscard]] std::uint64_t PassiveTraitBit(Bloodline::Passive a_passive);

    // Cross-system effects for the 64-bit traits.
    [[nodiscard]] double AddictionGainMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double AddictionDecayMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double WithdrawalSeverityMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double PregnancyMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double SalePriceMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double PurchaseChanceBonus(std::uint64_t a_traits);
    [[nodiscard]] double ConsentBonus(std::uint64_t a_traits);

    // Second-expansion levers.
    [[nodiscard]] double ExtractionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] int    MilkingChanceBonus(std::uint64_t a_traits);
    [[nodiscard]] double MilkWeightMultiplier(std::uint64_t a_traits);
    [[nodiscard]] int    SaleChanceBonus(std::uint64_t a_traits);

    // Phase 2: time-of-day, weather, moon and trait synergies.
    [[nodiscard]] bool   IsNight();
    [[nodiscard]] bool   IsDay();
    [[nodiscard]] bool   IsRaining();
    [[nodiscard]] bool   IsSnowing();
    [[nodiscard]] bool   IsClearWeather();
    [[nodiscard]] bool   IsCloudyWeather();
    [[nodiscard]] bool   IsFullMoon();
    [[nodiscard]] double NightProductionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double NightQualityMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double DayProductionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double DayQualityMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double WeatherProductionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double WeatherQualityMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double MoonProductionMultiplier(std::uint64_t a_traits);
    [[nodiscard]] double MoonQualityMultiplier(std::uint64_t a_traits);
}
