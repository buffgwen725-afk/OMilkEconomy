// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone data test for the 126-node (1 root + 4 branches x 5 rows) tree.
// Does not link the game.
#include "OME/BloodlineNodes.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <set>
#include <string_view>

namespace
{
    constexpr std::string_view KindText(OME::Bloodline::Kind a_kind)
    {
        switch (a_kind) {
        case OME::Bloodline::Kind::Mortal:
            return "Mortal";
        case OME::Bloodline::Kind::Vampire:
            return "Vampire";
        case OME::Bloodline::Kind::Werewolf:
            return "Werewolf";
        }
        return "?";
    }

    constexpr std::string_view SexText(OME::Bloodline::NodeSex a_sex)
    {
        return a_sex == OME::Bloodline::NodeSex::Male ? "Male" : "Female";
    }

    int failures = 0;

    void check(bool a_condition, std::string_view a_message)
    {
        if (!a_condition) {
            ++failures;
            std::cout << "FAIL: " << a_message << '\n';
        }
    }
}

int main()
{
    using namespace OME::Bloodline;
    const auto& nodes = Data::Nodes;
    check(nodes.size() == 126, "node count is 126");
    std::cout << "Nodes: " << nodes.size() << '\n';

    for (const auto kind : { Kind::Mortal, Kind::Vampire, Kind::Werewolf }) {
        for (const auto sex : { NodeSex::Female, NodeSex::Male }) {
            std::array<int, 21> slotCount{};
            std::array<int, 7>  rowCount{};
            std::array<int, 5>  branchCount{};
            std::set<std::uint32_t> bits;
            int count = 0;
            int maxRanks = 0;
            for (const auto& node : nodes) {
                if (node.kind != kind || node.sex != sex) {
                    continue;
                }
                ++count;
                check(node.slot < 21, "slot is 0-20");
                ++slotCount[node.slot];
                ++rowCount[node.row];
                ++branchCount[node.branch];
                maxRanks += node.maxRank;
                check(bits.insert(node.bit).second,
                    "node bits are unique inside a path/sex");
                check(node.bit != 0 && (node.bit & (node.bit - 1)) == 0,
                    "node bit is a single bit");
                check(node.bit == (1u << node.slot),
                    "node bit matches its slot");
                check(node.row >= 1 && node.row <= 6, "row is 1-6");
                check(node.cost >= 1 && node.cost <= 3, "cost is 1-3");
                check(node.maxRank >= 1 && node.maxRank <= 5,
                    "max rank is 1-5");
                check(node.productionPerRank != 0.0f ||
                          node.qualityPerRank != 0.0f ||
                          node.sharePerRank != 0.0f ||
                          node.passive != Passive::None,
                    "node has at least one effect");
                check(node.requiredLevel == 0 || node.requiredLevel == 20 ||
                          node.requiredLevel == 40 || node.requiredLevel == 60 ||
                          node.requiredLevel == 80 || node.requiredLevel == 100,
                    "skill gate is 0/20/40/60/80/100");
                if (node.slot == 0) {
                    check(node.row == 1, "root is row 1");
                    check(node.maxRank == 1, "root has one rank");
                    check(node.prerequisite == kNone,
                        "root has no prerequisite");
                } else if (node.slot >= 1 && node.slot <= 5) {
                    check(node.branch == static_cast<std::uint8_t>(Branch::Yield),
                        "slot 1-5 is yield");
                } else if (node.slot >= 6 && node.slot <= 10) {
                    check(node.branch == static_cast<std::uint8_t>(Branch::Quality),
                        "slot 6-10 is quality");
                } else if (node.slot >= 11 && node.slot <= 15) {
                    check(node.branch == static_cast<std::uint8_t>(Branch::Commerce),
                        "slot 11-15 is commerce");
                } else {
                    check(node.branch == static_cast<std::uint8_t>(Branch::Extraction),
                        "slot 16-20 is extraction");
                }
                if (node.prerequisite != kNone) {
                    bool found = false;
                    for (const auto& other : nodes) {
                        if (other.kind == kind && other.sex == sex &&
                            other.bit == node.prerequisite &&
                            other.row < node.row) {
                            found = true;
                            break;
                        }
                    }
                    check(found, "prerequisite exists in the same path/sex");
                }
                if (node.slot != 0) {
                    check(node.prerequisite != kNone,
                        "branch node has a prerequisite");
                }
            }
            check(count == 21, "twenty-one nodes per path/sex");
            check(rowCount[1] == 1, "one root node");
            for (int row = 2; row <= 6; ++row) {
                check(rowCount[row] == 4, "four nodes per branch row");
            }
            check(branchCount[static_cast<int>(Branch::Root)] == 1,
                "one root branch node");
            check(branchCount[static_cast<int>(Branch::Yield)] == 5,
                "five yield nodes");
            check(branchCount[static_cast<int>(Branch::Quality)] == 5,
                "five quality nodes");
            check(branchCount[static_cast<int>(Branch::Commerce)] == 5,
                "five commerce nodes");
            check(branchCount[static_cast<int>(Branch::Extraction)] == 5,
                "five extraction nodes");
            for (int slot = 0; slot < 21; ++slot) {
                check(slotCount[slot] == 1,
                    "each slot appears exactly once");
            }
            for (const int slot : { 5, 10, 15, 20 }) {
                const auto it = std::find_if(nodes.begin(), nodes.end(),
                    [kind, sex, slot](const NodeInfo& a_node) {
                        return a_node.kind == kind && a_node.sex == sex &&
                               a_node.slot == slot;
                    });
                check(it != nodes.end() && it->passive != Passive::None,
                    "capstone slots have a passive");
                check(it != nodes.end() && it->maxRank == 5,
                    "capstone passive has five ranks");
            }
            std::cout << KindText(kind) << '/' << SexText(sex) << ": "
                      << count << " nodes, " << maxRanks << " max ranks\n";
        }
    }

    const auto findNode = [&](Kind a_kind, NodeSex a_sex, int a_slot) {
        for (const auto& node : nodes) {
            if (node.kind == a_kind && node.sex == a_sex &&
                node.slot == a_slot) {
                return &node;
            }
        }
        return static_cast<const NodeInfo*>(nullptr);
    };
    const auto* mortalYield = findNode(Kind::Mortal, NodeSex::Female, 1);
    const auto* vampireYield = findNode(Kind::Vampire, NodeSex::Female, 1);
    const auto* werewolfYield = findNode(Kind::Werewolf, NodeSex::Female, 1);
    const auto* mortalQuality = findNode(Kind::Mortal, NodeSex::Female, 6);
    const auto* vampireQuality = findNode(Kind::Vampire, NodeSex::Female, 6);
    const auto* werewolfQuality = findNode(Kind::Werewolf, NodeSex::Female, 6);
    check(mortalYield && vampireYield && werewolfYield &&
              vampireYield->productionPerRank <
                  mortalYield->productionPerRank &&
              mortalYield->productionPerRank <
                  werewolfYield->productionPerRank,
        "production branches differ by bloodline");
    check(mortalQuality && vampireQuality && werewolfQuality &&
              vampireQuality->qualityPerRank >
                  mortalQuality->qualityPerRank &&
              mortalQuality->qualityPerRank >
                  werewolfQuality->qualityPerRank,
        "quality branches differ by bloodline");

    if (failures == 0) {
        std::cout << "PASS: bloodline data\n";
        return 0;
    }
    std::cout << "FAILED: " << failures << " check(s)\n";
    return 1;
}

