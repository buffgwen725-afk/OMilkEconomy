// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "OME/Bloodline.h"

#include <array>
#include <cstdint>

namespace OME::Bloodline::Data
{
    // Pure data: no RE types. Kept in a header so it can be validated by a
    // standalone test without linking the game/runtime side of Bloodline.cpp.
    //
    // One root + four branches x five slots + a three-node Forbidden
    // dead-end branch + four row-6 leaves = 28 nodes per path/sex (168 total).
    // Female nodes (milk) and male nodes (semen) are separate masks. The male
    // entries intentionally reuse the same slot positions as the female rows.
    //
    // Slots:
    //   0      root
    //   1..5   yield (production): two shared, two forks, capstone
    //   6..10  quality: two shared, two forks, capstone
    //   11..15 commerce: two shared, two forks, capstone
    //   16..20 extraction: two shared, two forks, capstone
    //
    // Rows 2, 3 and 5 gate at 20/40/100; both row-4 forks gate at 60.
    // The capstone requires both fork nodes.
    constexpr NodeInfo makeNode(Node a_bit, Kind a_kind, const char* a_name,
        const char* a_description, int a_cost, Node a_prerequisite,
        const char* a_skillName, int a_skillActorValue, int a_row,
        int a_requiredLevel, NodeSex a_sex, int a_maxRank,
        float a_productionPerRank, float a_qualityPerRank,
        float a_sharePerRank, std::uint8_t a_slot, std::uint8_t a_branch,
        Passive a_passive, float a_passivePerRank)
    {
        return { a_bit, a_kind, a_name, a_description, a_cost, a_prerequisite,
            a_skillName, a_skillActorValue, a_row, a_requiredLevel, a_sex,
            a_maxRank, a_productionPerRank, a_qualityPerRank, a_sharePerRank,
            a_slot, a_branch, a_passive, a_passivePerRank };
    }

    constexpr int RowCost(int a_row)
    {
        // Row 1 root, then 1/2/2/3/3.
        switch (a_row) {
        case 1:
            return 1;
        case 2:
            return 1;
        case 3:
        case 4:
            return 2;
        default:
            return 3;
        }
    }

    constexpr std::array<const char*, 5> kYieldFemale{ {
        "Flowing Veins", "Deep Reserve", "Endless Spring",
        "Font of Plenty", "Overflow"
    } };
    constexpr std::array<const char*, 5> kYieldMale{ {
        "Seed Flow", "Deep Reserve", "Endless Spring",
        "Font of Plenty", "Overflow"
    } };
    constexpr std::array<const char*, 5> kQualityFemale{ {
        "Sweet Cream", "Refined Essence", "Pristine Drop",
        "Perfect Vintage", "Dense Promise"
    } };
    constexpr std::array<const char*, 5> kQualityMale{ {
        "Rich Seed", "Refined Essence", "Pristine Drop",
        "Perfect Vintage", "Dense Promise"
    } };
    constexpr std::array<const char*, 5> kCommerceFemale{ {
        "Honeyed Words", "Market Sense", "Golden Contacts",
        "Milk Baron", "Merchant's Favor"
    } };
    constexpr std::array<const char*, 5> kCommerceMale{ {
        "Honeyed Words", "Market Sense", "Golden Contacts",
        "Seed Baron", "Merchant's Favor"
    } };
    constexpr std::array<const char*, 5> kExtractionFemale{ {
        "Steady Hands", "Eager Flow", "Deep Draw",
        "Master Milker", "Perfect Extraction"
    } };
    constexpr std::array<const char*, 5> kExtractionMale{ {
        "Steady Hands", "Eager Flow", "Deep Draw",
        "Master Milker", "Perfect Extraction"
    } };

    constexpr std::array<int, 5> kYieldGates{ 20, 40, 60, 60, 100 };
    constexpr std::array<int, 5> kQualityGates{ 20, 40, 60, 60, 100 };
    constexpr std::array<int, 5> kCommerceGates{ 20, 40, 60, 60, 100 };
    constexpr std::array<int, 5> kExtractionGates{ 20, 40, 60, 60, 100 };

    constexpr std::array<float, 4> kYieldBase{ 0.020f, 0.025f, 0.030f, 0.035f };
    constexpr std::array<float, 4> kQualityBase{ 0.020f, 0.025f, 0.030f, 0.035f };
    constexpr std::array<float, 4> kCommerceBase{ 0.010f, 0.015f, 0.020f, 0.025f };

    constexpr std::array<NodeInfo, 168> BuildNodes()
    {
        std::array<NodeInfo, 168> nodes{};
        int index = 0;

        const auto addSet = [&nodes, &index](Kind a_kind, NodeSex a_sex,
            const char* a_rootName, const char* a_baronName,
            const char* a_rootSkill, int a_rootActorValue,
            const char* a_yieldSkill, int a_yieldActorValue,
            const char* a_qualitySkill, int a_qualityActorValue,
            const char* a_commerceSkill, int a_commerceActorValue,
            float a_yieldScale, float a_qualityScale, float a_shareScale) {
            const auto& yieldNames = a_sex == NodeSex::Female ?
                                         kYieldFemale : kYieldMale;
            const auto& qualityNames = a_sex == NodeSex::Female ?
                                           kQualityFemale : kQualityMale;
            const auto& commerceNames = a_sex == NodeSex::Female ?
                                            kCommerceFemale : kCommerceMale;
            const auto& extractionNames = a_sex == NodeSex::Female ?
                                              kExtractionFemale : kExtractionMale;

            // Root.
            nodes[index++] = makeNode(1u << 0, a_kind, a_rootName, "", 1,
                kNone, a_rootSkill, a_rootActorValue, 1, 0, a_sex, 1,
                0.01f, 0.01f, 0.0f, 0,
                static_cast<std::uint8_t>(Branch::Root), Passive::None, 0.0f);

            // Yield branch (production).
            for (int i = 0; i < 5; ++i) {
                const int slot = 1 + i;
                const int row = i < 2 ? 2 + i : (i < 4 ? 4 : 5);
                const bool capstone = i == 4;
                const int base = slot - i;
                const Node prereq = i == 0 ? (1u << 0) :
                    i == 1 ? (1u << static_cast<std::uint32_t>(base)) :
                    i < 4 ? (1u << static_cast<std::uint32_t>(base + 1)) :
                    ((1u << static_cast<std::uint32_t>(base + 2)) |
                        (1u << static_cast<std::uint32_t>(base + 3)));
                nodes[index++] = makeNode(1u << slot, a_kind, yieldNames[i], "",
                    RowCost(row), prereq, a_yieldSkill, a_yieldActorValue, row,
                    kYieldGates[i], a_sex, capstone ? 5 : 3,
                    capstone ? 0.0f : kYieldBase[i] * a_yieldScale, 0.0f, 0.0f,
                    static_cast<std::uint8_t>(slot),
                    static_cast<std::uint8_t>(Branch::Yield),
                    capstone ? Passive::Overflow : Passive::None,
                    capstone ? 0.20f : 0.0f);
            }

            // Quality branch.
            for (int i = 0; i < 5; ++i) {
                const int slot = 6 + i;
                const int row = i < 2 ? 2 + i : (i < 4 ? 4 : 5);
                const bool capstone = i == 4;
                const int base = slot - i;
                const Node prereq = i == 0 ? (1u << 0) :
                    i == 1 ? (1u << static_cast<std::uint32_t>(base)) :
                    i < 4 ? (1u << static_cast<std::uint32_t>(base + 1)) :
                    ((1u << static_cast<std::uint32_t>(base + 2)) |
                        (1u << static_cast<std::uint32_t>(base + 3)));
                nodes[index++] = makeNode(1u << slot, a_kind, qualityNames[i], "",
                    RowCost(row), prereq, a_qualitySkill, a_qualityActorValue, row,
                    kQualityGates[i], a_sex, capstone ? 5 : 3, 0.0f,
                    capstone ? 0.0f : kQualityBase[i] * a_qualityScale, 0.0f,
                    static_cast<std::uint8_t>(slot),
                    static_cast<std::uint8_t>(Branch::Quality),
                    capstone ? Passive::DenseChance : Passive::None,
                    capstone ? 20.0f : 0.0f);
            }

            // Commerce branch.
            for (int i = 0; i < 5; ++i) {
                const int slot = 11 + i;
                const int row = i < 2 ? 2 + i : (i < 4 ? 4 : 5);
                const bool capstone = i == 4;
                const int base = slot - i;
                const Node prereq = i == 0 ? (1u << 0) :
                    i == 1 ? (1u << static_cast<std::uint32_t>(base)) :
                    i < 4 ? (1u << static_cast<std::uint32_t>(base + 1)) :
                    ((1u << static_cast<std::uint32_t>(base + 2)) |
                        (1u << static_cast<std::uint32_t>(base + 3)));
                const char* name = capstone ? a_baronName : commerceNames[i];
                nodes[index++] = makeNode(1u << slot, a_kind, name, "",
                    RowCost(row), prereq, a_commerceSkill, a_commerceActorValue, row,
                    kCommerceGates[i], a_sex, capstone ? 5 : 3, 0.0f, 0.0f,
                    capstone ? 0.0f : kCommerceBase[i] * a_shareScale,
                    static_cast<std::uint8_t>(slot),
                    static_cast<std::uint8_t>(Branch::Commerce),
                    capstone ? Passive::MerchantFavor : Passive::None,
                    capstone ? 20.0f : 0.0f);
            }

            // Extraction branch.
            for (int i = 0; i < 5; ++i) {
                const int slot = 16 + i;
                const int row = i < 2 ? 2 + i : (i < 4 ? 4 : 5);
                const bool capstone = i == 4;
                const int base = slot - i;
                const Node prereq = i == 0 ? (1u << 0) :
                    i == 1 ? (1u << static_cast<std::uint32_t>(base)) :
                    i < 4 ? (1u << static_cast<std::uint32_t>(base + 1)) :
                    ((1u << static_cast<std::uint32_t>(base + 2)) |
                        (1u << static_cast<std::uint32_t>(base + 3)));
                nodes[index++] = makeNode(1u << slot, a_kind,
                    extractionNames[i], "", RowCost(row), prereq,
                    a_rootSkill, a_rootActorValue, row, kExtractionGates[i],
                    a_sex, capstone ? 5 : 3, 0.0f, 0.0f, 0.0f,
                    static_cast<std::uint8_t>(slot),
                    static_cast<std::uint8_t>(Branch::Extraction),
                    Passive::Extraction, capstone ? 0.02f : 0.01f);
            }

            // Forbidden dead-end branch: three optional single-rank nodes
            // hanging from the root in the centre of the tree. They have no
            // stat ranks; each one grants an innate trait instead.
            constexpr std::array<const char*, 3> forbiddenNames{ {
                "Tainted Nectar", "Moonlit Pact", "Scarlet Name"
            } };
            constexpr std::array<int, 3> forbiddenCosts{ { 2, 2, 3 } };
            for (int i = 0; i < 3; ++i) {
                const int slot = 21 + i;
                const Node prereq = i == 0 ? (1u << 0) :
                    (1u << static_cast<std::uint32_t>(slot - 1));
                nodes[index++] = makeNode(1u << slot, a_kind,
                    forbiddenNames[i], "", forbiddenCosts[i], prereq,
                    nullptr, -1, 2 + i, 0, a_sex, 1, 0.0f, 0.0f, 0.0f,
                    static_cast<std::uint8_t>(slot),
                    static_cast<std::uint8_t>(Branch::Forbidden),
                    Passive::None, 0.0f);
            }

            // Row-6 branch leaves: optional single-rank trait nodes on top of
            // each capstone. They are dead ends, but give the tree more
            // variety without consuming rank bits.
            constexpr std::array<const char*, 4> leafNames{ {
                "Eternal Spring", "Golden Drop", "Gilded Tongue", "Bottomless"
            } };
            constexpr std::array<int, 4> capstoneSlots{ { 5, 10, 15, 20 } };
            for (int i = 0; i < 4; ++i) {
                const int slot = 24 + i;
                nodes[index++] = makeNode(1u << slot, a_kind,
                    leafNames[i], "", 3, 1u << capstoneSlots[i],
                    nullptr, -1, 6, 0, a_sex, 1, 0.0f, 0.0f, 0.0f,
                    static_cast<std::uint8_t>(slot),
                    static_cast<std::uint8_t>(1 + i),
                    Passive::None, 0.0f);
            }
        };

        // Mortal: balanced. Restoration feeds milk; Alteration feeds seed.
        addSet(Kind::Mortal, NodeSex::Female, "Mortal Milk Root",
            "Merchant's Favor", "Restoration", 22, "Restoration", 22,
            "Alchemy", 16, "Speech", 17,
            1.0f, 1.0f, 1.0f);
        addSet(Kind::Mortal, NodeSex::Male, "Mortal Seed Root",
            "Merchant's Favor", "Restoration", 22, "Alteration", 12,
            "Alchemy", 16, "Speech", 17,
            1.0f, 1.0f, 1.0f);

        // Vampire: quality/commerce leaning. Illusion feeds the yield branch.
        addSet(Kind::Vampire, NodeSex::Female, "Sanguine Milk Root",
            "Merchant's Favor", "Illusion", 21, "Illusion", 21,
            "Enchanting", 17, "Speech", 17,
            0.8f, 1.3f, 1.2f);
        addSet(Kind::Vampire, NodeSex::Male, "Sanguine Seed Root",
            "Merchant's Favor", "Illusion", 21, "Illusion", 21,
            "Enchanting", 17, "Speech", 17,
            0.8f, 1.3f, 1.2f);

        // Werewolf: production leaning. One-Handed feeds the yield branch.
        addSet(Kind::Werewolf, NodeSex::Female, "Feral Milk Root",
            "Merchant's Favor", "One-Handed", 6, "One-Handed", 6,
            "Alchemy", 16, "Speech", 17,
            1.3f, 0.8f, 1.0f);
        addSet(Kind::Werewolf, NodeSex::Male, "Feral Seed Root",
            "Merchant's Favor", "One-Handed", 6, "One-Handed", 6,
            "Alchemy", 16, "Speech", 17,
            1.3f, 0.8f, 1.0f);

        return nodes;
    }

    inline constexpr std::array<NodeInfo, 168> Nodes = BuildNodes();
}
