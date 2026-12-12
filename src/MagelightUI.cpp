// SPDX-License-Identifier: GPL-3.0-or-later
// Optional Magelight page for the OMilkEconomy panel: player status, maids,
// bloodline tree, market and trait codex. The tree is a gameplay UI, not a
// settings page: without Magelight it is not registered and Bloodline::Unlock
// refuses to run.

#include "OME/MagelightUI.h"

#include "OME/Bloodline.h"
#include "OME/Config.h"
#include "OME/Driver.h"
#include "OME/Engine.h"
#include "OME/Factions.h"
#include "OME/Features.h"
#include "OME/Info.h"
#include "OME/Integrations.h"
#include "OME/Locale.h"
#include "OME/Magelight.h"
#include "OME/Management.h"
#include "OME/Market.h"
#include "OME/NpcTree.h"
#include "OME/Portraits.h"
#include "OME/State.h"
#include "OME/Traits.h"
#include "OME/Withdrawal.h"

#include <RE/P/PlayerCharacter.h>
#include <RE/T/TESForm.h>
#include <SKSE/Logger.h>

#include <MagelightUI_Mod.h>
#include <PrismaUI_API.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iterator>
#include <string>
#include <windows.h>

namespace
{
    MAGELIGHT_API::MagelightMod g_mod;
    MAGELIGHT_API::ViewId       g_view{ 0 };
    MAGELIGHT_API::ViewId       g_hudView{ 0 };
    PRISMA_UI_API::IVPrismaUI1* g_prisma{ nullptr };
    PrismaView                  g_prismaHud{ 0 };
    std::atomic<bool>           g_registered{ false };
    std::atomic<bool>           g_pushQueued{ false };
    std::atomic<bool>           g_hudPushQueued{ false };
    std::atomic<bool>           g_hudVisible{ true };
    std::uint32_t               g_boundHotkey{ 0 };

    std::filesystem::path GameRoot()
    {
        wchar_t buffer[32768]{};
        const auto length = GetModuleFileNameW(nullptr, buffer,
            static_cast<DWORD>(std::size(buffer)));
        if (length == 0 || length >= std::size(buffer)) {
            return {};
        }
        return std::filesystem::path(buffer).parent_path();
    }

    std::filesystem::path PagePath()
    {
        auto root = GameRoot();
        if (root.empty()) {
            return {};
        }
        return root / "Data" / "Magelight" / "OMilkEconomy" /
               "views" / "panel" / "index.html";
    }

    std::filesystem::path HudPagePath()
    {
        auto root = GameRoot();
        if (root.empty()) {
            return {};
        }
        return root / "Data" / "Magelight" / "OMilkEconomy" /
               "views" / "hud" / "index.html";
    }

    std::filesystem::path PrismaHudPagePath()
    {
        auto root = GameRoot();
        if (root.empty()) {
            return {};
        }
        return root / "Data" / "PrismaUI" / "views" / "OMilkEconomy" /
               "hud.html";
    }

    bool ShouldUsePrismaHud()
    {
        if (!OME::Integrations::IsDetected(OME::Integrations::ID::UIHOLD)) {
            return false;
        }
        const auto root = GameRoot();
        if (root.empty()) {
            return false;
        }
        const auto ini = root / "Data" / "SKSE" / "Plugins" / "UIHOLD.ini";
        if (!std::filesystem::exists(ini)) {
            return false;
        }
        const int bHud = GetPrivateProfileIntW(L"General", L"bHud", 1,
            ini.c_str());
        if (bHud == 0) {
            return false;  // UIHOLD HUD off: use the Magelight HUD view
        }
        const int host = GetPrivateProfileIntW(L"General", L"iScreenHost", 0,
            ini.c_str());
        if (host != 2) {
            return false;  // 0 = auto (Magelight here), 1 = Magelight
        }
        return GetModuleHandleW(L"PrismaUI.dll") != nullptr;
    }

    int iconState(double a_percent)
    {
        if (a_percent >= 100.0) return 4;
        if (a_percent >= 75.0) return 3;
        if (a_percent >= 50.0) return 2;
        if (a_percent >= 25.0) return 1;
        return 0;
    }

    struct NodeUiText
    {
        std::string name;
        std::string description;
        std::string skillName;
        std::string branchName;
        std::string passiveName;
        std::array<std::string, 6> effects;
    };

    struct NodeTextCache
    {
        std::array<NodeUiText, 126> nodes;
        std::string               maxed;
        std::uint32_t             revision{ 0 };
        bool                      valid{ false };
    };

    // Node names/effects only change when locale.ini is reloaded. Reuse the
    // formatted strings across Magelight refreshes instead of rebuilding 126
    // nodes (with several locale lookups each) every time.
    [[nodiscard]] const NodeTextCache& nodeTextForLocale()
    {
        static thread_local NodeTextCache cache;
        const auto revision = OME::Locale::Revision();
        if (cache.valid && cache.revision == revision) {
            return cache;
        }
        const auto& nodes = OME::Bloodline::Nodes();
        for (std::size_t i = 0; i < nodes.size() && i < cache.nodes.size();
             ++i) {
            const auto& node = nodes[i];
            auto& text = cache.nodes[i];
            text.name = OME::Bloodline::NodeName(node);
            text.description = OME::Bloodline::NodeDescription(node);
            text.skillName = "Milk Maid level";
            text.branchName = OME::Bloodline::BranchLabel(
                static_cast<OME::Bloodline::Branch>(node.branch));
            text.passiveName = OME::Bloodline::PassiveLabel(node.passive);
            for (int rank = 0; rank <= node.maxRank && rank < 6; ++rank) {
                text.effects[static_cast<std::size_t>(rank)] =
                    OME::Bloodline::NodeEffectText(node, rank);
            }
        }
        cache.maxed = OME::Locale::Get("bloodline.effect.max");
        cache.revision = revision;
        cache.valid = true;
        return cache;
    }

    void PushState();

    void PushStateTask(void*)
    {
        g_pushQueued.store(false, std::memory_order_release);
        PushState();
    }

    void PostRefresh()
    {
        if (g_pushQueued.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        auto* v4 = g_mod.v4();
        if (v4 && v4->hostVersionNumber >= 3001 && v4->PostGameTask) {
            if (v4->PostGameTask(&PushStateTask, nullptr) !=
                MAGELIGHT_API::Result::Ok) {
                g_pushQueued.store(false, std::memory_order_release);
                PushState();
            }
        } else {
            g_pushQueued.store(false, std::memory_order_release);
            PushState();
        }
    }

    nlohmann::json BuildHudJson()
    {
        const auto& hud = OME::Config::Get().hud;
        nlohmann::json j;
        j["x"] = hud.widgetX;
        j["y"] = hud.widgetY;
        j["scale"] = (std::clamp)(hud.widgetScalePercent / 100.0 * 1.5, 0.5, 3.0);
        j["numberMode"] = hud.widgetBarLabelMode;  // 0 off, 1 %, 2 units, 3 L
        j["visible"] = false;
        j["milk"] = { { "state", 0 }, { "percent", 0.0 }, { "units", 0.0 },
            { "liters", 0.0 }, { "visible", false } };
        j["conversion"] = { { "state", 0 }, { "percent", 0.0 },
            { "units", 0.0 }, { "liters", 0.0 }, { "visible", false } };
        j["semen"] = { { "state", 0 }, { "percent", 0.0 }, { "units", 0.0 },
            { "liters", 0.0 }, { "visible", false } };

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return j;
        }
        const auto state = OME::State::InspectHud(player->GetFormID());
        if (!state.exists) {
            return j;
        }

        const bool isMale = OME::Factions::IsMale(player);
        const bool isFuta = OME::Factions::IsFuta(player);
        const bool hasSemen = isMale || isFuta ||
                              state.semenUnits > 0.0 ||
                              state.totalSemenProducedUnits > 0.0;
        const double unitsPerLiter =
            static_cast<double>(OME::Config::Get().production.unitsPerLiter);
        const double liters = unitsPerLiter > 0.0 ?
                                  state.totalProducedUnits / unitsPerLiter :
                                  0.0;
        const double capacity = OME::Engine::CapacityUnits(
            state.totalProducedUnits);
        const double fullness = capacity > 0.0 ?
                                    state.fullnessUnits / capacity * 100.0 :
                                    0.0;
        const double semenLiters = unitsPerLiter > 0.0 ?
                                       state.totalSemenProducedUnits /
                                           unitsPerLiter :
                                       0.0;
        const double semenCapacity = OME::Engine::SemenCapacityUnits(
            state.totalSemenProducedUnits);
        const double semenPercent = semenCapacity > 0.0 ?
                                        state.semenUnits / semenCapacity *
                                            100.0 :
                                        0.0;

        OME::Engine::Context conversionContext;
        conversionContext.gameTime = OME::State::CurrentGameTime();
        conversionContext.isMale = isMale;
        conversionContext.hasPregnancyMod =
            OME::Integrations::IsActive(OME::Integrations::ID::FMR);
        conversionContext.isPregnant =
            conversionContext.hasPregnancyMod &&
            OME::Factions::HasPregnancyFaction(player);
        const double conversion = OME::Engine::ConversionProgress(
            state, conversionContext, conversionContext.gameTime);

        bool show = true;
        switch (hud.widgetRelevanceMode) {
        case 1:
            show = state.isMilkMaid;
            break;
        case 2:
            show = fullness >= static_cast<double>(hud.widgetRelevancePercent);
            break;
        case 3:
            show = fullness >=
                static_cast<double>(OME::Config::Get().economy.npcSaleThresholdPercent);
            break;
        case 0:
        default:
            show = true;
            break;
        }
        show = show || hasSemen;
        // The menu event normally hides the HUD before the next refresh. The
        // explicit menu check is a safety net for menus that do not pause the
        // game and for refreshes that race the menu-open event.
        const bool menuOpen = OME::Driver::IsBlockingMenuOpen();
        j["visible"] = show &&
                       g_hudVisible.load(std::memory_order_acquire) &&
                       !menuOpen;
        j["milk"] = { { "state", iconState(fullness) },
            { "percent", fullness },
            { "units", state.fullnessUnits },
            { "liters", liters },
            { "visible", show && !isMale } };
        j["conversion"] = { { "state", iconState(conversion) },
            { "percent", conversion },
            { "units", 0.0 },
            { "liters", 0.0 },
            { "visible", show && hud.showConversionBar } };
        j["semen"] = { { "state", iconState(semenPercent) },
            { "percent", semenPercent },
            { "units", state.semenUnits },
            { "liters", semenLiters },
            { "visible", show && hasSemen } };
        return j;
    }

    void PushHudState()
    {
        const auto text = BuildHudJson().dump();
        if (g_prismaHud && g_prisma) {
            g_prisma->InteropCall(g_prismaHud, "setHudState", text.c_str());
            return;
        }
        if (!g_hudView) {
            return;
        }
        auto* v4 = g_mod.v4();
        if (!v4) {
            return;
        }
        (void)v4->InteropCall(g_hudView, "setHudState", text.c_str());
    }

    void PostHudRefresh()
    {
        if (!g_hudView && !g_prismaHud) {
            return;
        }
        if (g_hudPushQueued.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([]() {
                g_hudPushQueued.store(false, std::memory_order_release);
                PushHudState();
            });
        } else {
            g_hudPushQueued.store(false, std::memory_order_release);
            PushHudState();
        }
    }

    void OnHudDomReady(MAGELIGHT_API::ViewId a_view)
    {
        if (a_view == g_hudView) {
            PostHudRefresh();
        }
    }

    void OnPrismaDomReady(PrismaView a_view)
    {
        if (a_view == g_prismaHud) {
            PostHudRefresh();
        }
    }

    struct UnlockTask
    {
        std::uint32_t id{ 0 };
    };

    void UnlockTaskFn(void* a_user)
    {
        auto* task = static_cast<UnlockTask*>(a_user);
        if (!task) {
            return;
        }
        (void)OME::Bloodline::UnlockById(task->id);
        delete task;
        PushState();
    }

    struct ManageTask
    {
        std::string   action;
        std::uint32_t formID{ 0 };
        std::uint8_t  sex{ 0 };
        std::uint32_t nodeID{ 0 };
    };

    void ManageTaskFn(void* a_user)
    {
        auto* task = static_cast<ManageTask*>(a_user);
        if (!task) {
            return;
        }
        auto* actor = RE::TESForm::LookupByID<RE::Actor>(task->formID);
        if (task->action == "release") {
            OME::Management::Release(task->formID);
        } else if (task->action == "contract") {
            (void)OME::Management::CycleContract(task->formID);
        } else if (task->action == "contractKind") {
            if (actor) {
                (void)OME::Management::CycleContractKind(actor);
            }
        } else if (task->action == "treeunlock") {
            (void)OME::Management::UnlockTreeSkill(task->nodeID);
        } else if (task->action == "post") {
            (void)OME::Management::AssignHere(task->formID);
        } else if (actor) {
            if (task->action == "collect") {
                (void)OME::Management::TryCollect(actor);
            } else if (task->action == "quota") {
                (void)OME::Management::CycleQuota(actor);
            } else if (task->action == "role") {
                (void)OME::Management::CycleRole(actor);
            } else if (task->action == "move" &&
                       OME::Management::IsFollower(actor)) {
                if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                    (void)OME::Management::Assign(
                        actor, OME::Management::LocationName(player));
                }
            } else if (task->action == "npcunlock") {
                (void)OME::NpcTree::Allocate(actor,
                    task->sex == 1 ? OME::Bloodline::NodeSex::Male :
                                     OME::Bloodline::NodeSex::Female,
                    task->nodeID);
            }
        }
        delete task;
        PushState();
    }

    void OnManage(MAGELIGHT_API::ViewId, const char* a_argument, void*)
    {
        const std::string value = a_argument ? a_argument : "";
        const auto colon = value.find(':');
        if (colon == std::string::npos) {
            return;
        }
        auto* task = new ManageTask{ value.substr(0, colon) };
        if (task->action == "npcunlock") {
            const auto rest = value.substr(colon + 1);
            const auto first = rest.find(':');
            const auto second = first == std::string::npos ?
                                    std::string::npos :
                                    rest.find(':', first + 1);
            if (first == std::string::npos || second == std::string::npos) {
                delete task;
                return;
            }
            task->formID = static_cast<std::uint32_t>(std::strtoul(
                rest.substr(0, first).c_str(), nullptr, 0));
            task->sex = static_cast<std::uint8_t>(std::strtoul(
                rest.substr(first + 1, second - first - 1).c_str(),
                nullptr, 0));
            task->nodeID = static_cast<std::uint32_t>(std::strtoul(
                rest.substr(second + 1).c_str(), nullptr, 0));
        } else {
            if (task->action == "treeunlock") {
                task->nodeID = static_cast<std::uint32_t>(std::strtoul(
                    value.c_str() + colon + 1, nullptr, 0));
            } else {
                task->formID = static_cast<std::uint32_t>(std::strtoul(
                    value.c_str() + colon + 1, nullptr, 0));
            }
        }
        auto* v4 = g_mod.v4();
        if (v4 && v4->hostVersionNumber >= 3001 && v4->PostGameTask) {
            if (v4->PostGameTask(&ManageTaskFn, task) !=
                MAGELIGHT_API::Result::Ok) {
                delete task;
            }
        } else {
            ManageTaskFn(task);
        }
    }

    void OnDomReady(MAGELIGHT_API::ViewId a_view)
    {
        if (a_view == g_view) {
            // DOM-ready arrives on the page/render thread, not the game thread.
            // Post the game-state read before touching RE/actor values.
            PostRefresh();
        }
    }

    void OnRefresh(MAGELIGHT_API::ViewId, const char*, void*)
    {
        PostRefresh();
    }

    void OnEnter(MAGELIGHT_API::ViewId a_view)
    {
        if (a_view == g_view) {
            // UI mode entered: the page is now visible and focused. Push a
            // fresh state immediately instead of waiting for the next event.
            PostRefresh();
        }
    }

    void OnUnlock(MAGELIGHT_API::ViewId, const char* a_argument, void*)
    {
        const char* argument = a_argument ? a_argument : "";
        if (!*argument) {
            return;
        }
        const auto id = static_cast<std::uint32_t>(
            std::strtoul(argument, nullptr, 0));
        SKSE::log::debug("OME: Magelight unlock request {}", id);
        auto* task = new UnlockTask{ id };
        auto* v4 = g_mod.v4();
        if (v4 && v4->hostVersionNumber >= 3001 && v4->PostGameTask) {
            if (v4->PostGameTask(&UnlockTaskFn, task) != MAGELIGHT_API::Result::Ok) {
                delete task;
            }
        } else {
            UnlockTaskFn(task);
        }
    }

    void OnClose(MAGELIGHT_API::ViewId, const char*, void*)
    {
        // Portrait renders only run while the page is open.
        OME::Portraits::CancelPending();
        if (auto* v4 = g_mod.v4()) {
            (void)v4->ReleaseUIMode(g_mod.id());
        }
    }

    void PushState()
    {
        if (!g_view || !g_mod.v4()) {
            return;
        }
        // Do not build the full roster/tree payload while the page is hidden
        // (for example an automatic refresh during a load). The page asks for
        // state again when it becomes visible.
        if (g_mod.v4()->hostVersionNumber >= 11000 &&
            g_mod.uiModeView() != g_view) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        // DOM-ready can arrive while a save is still loading. Wait for the
        // player's 3D before building the level-based bloodline payload.
        if (!player || !player->Is3DLoaded()) {
            return;
        }
        // At most one portrait per state push: the page polls while
        // portraitsPending is set, so missing maids fill in over a few seconds
        // without a long frame hitch.
        (void)OME::Portraits::ProcessPending(1);

        const auto kind = OME::Bloodline::DetectKind(player);
        const auto race = OME::Bloodline::DetectRace(player);
        const auto state = OME::State::InspectBloodline(player->GetFormID());
        const auto sex = OME::Bloodline::DetectSex(player);
        const bool showFemale = sex != OME::Bloodline::PlayerSex::Male;
        const bool showMale = sex != OME::Bloodline::PlayerSex::Female;
        const auto& allNodes = OME::Bloodline::Nodes();

        const auto& nodeText = nodeTextForLocale();
        const auto& maxedText = nodeText.maxed;

        const auto label = [](const char* a_key, const char* a_fallback) {
            const auto value = OME::Locale::Get(a_key);
            return value.empty() || value == std::string(a_key) ?
                       std::string(a_fallback) :
                       value;
        };
        const auto npcNextCost = [](int a_earned, bool a_milk) {
            const auto& cfg = OME::Config::Get().bloodline;
            const double base = (a_milk ? cfg.milkBaseLiters :
                                           cfg.semenBaseLiters) *
                                (std::max)(0.1, cfg.npcCostMultiplier);
            const double growth = 1.0 + cfg.growthPercent / 100.0;
            return (std::clamp)(base * std::pow(growth,
                                    static_cast<double>((std::max)(0, a_earned))),
                0.1, 1000000.0);
        };

        const auto buildTree = [&](OME::Bloodline::Kind a_kind,
                                   OME::Bloodline::NodeSex a_nodeSex,
                                   std::uint32_t a_mask, std::uint64_t a_ranks,
                                   int a_points, double a_progress, int a_earned,
                                   bool a_npc, bool a_managed,
                                   RE::Actor* a_actor) {
            const int earned = a_npc ? a_earned :
                OME::Bloodline::EffectiveEarned(a_mask, a_points, a_earned,
                    a_nodeSex);
            const auto effectiveRanks = OME::Bloodline::EffectiveRanks(
                a_mask, a_ranks, a_nodeSex);
            const double next = a_npc ?
                npcNextCost(earned, a_nodeSex == OME::Bloodline::NodeSex::Female) :
                (a_nodeSex == OME::Bloodline::NodeSex::Male ?
                        OME::Bloodline::NextSemenPointCost(earned) :
                        OME::Bloodline::NextMilkPointCost(earned));
            nlohmann::json tree;
            tree["points"] = a_points;
            tree["progress"] = a_progress;
            tree["progressMax"] = next;
            tree["earned"] = earned;
            tree["level"] = earned;
            tree["maxNodes"] = OME::Bloodline::kSlotsPerTree;
            tree["npc"] = a_npc;
            tree["managed"] = a_managed;

            int unlockedNodes = 0;
            int totalRanks = 0;
            int maxTotalRanks = 0;
            auto nodeJson = nlohmann::json::array();
            for (std::size_t i = 0; i < allNodes.size(); ++i) {
                const auto& node = allNodes[i];
                if (node.kind != a_kind || node.sex != a_nodeSex) {
                    continue;
                }
                const int nodeRank = OME::Bloodline::RankOfNode(
                    node, a_mask, effectiveRanks);
                const bool unlocked = nodeRank > 0;
                const bool prereq = node.prerequisite == OME::Bloodline::kNone ||
                                    (a_mask & node.prerequisite) ==
                                        node.prerequisite;
                const int gateLevel = node.requiredLevel > 0 ?
                                          (std::max)(1, node.requiredLevel / 4) :
                                          0;
                const bool levelOk = a_npc || gateLevel <= 0 ||
                                     earned >= gateLevel;
                const bool canUnlock = !unlocked && prereq && levelOk &&
                                       (!a_npc || a_managed) &&
                                       a_points >= node.cost;
                const bool canUpgrade = unlocked &&
                                        nodeRank < node.maxRank &&
                                        a_points >= 1 &&
                                        (!a_npc || a_managed);
                if (unlocked) {
                    ++unlockedNodes;
                }
                totalRanks += nodeRank;
                maxTotalRanks += node.maxRank;

                std::uint32_t parentID = UINT32_MAX;
                auto parents = nlohmann::json::array();
                if (node.prerequisite != OME::Bloodline::kNone) {
                    for (std::size_t p = 0; p < allNodes.size(); ++p) {
                        if (allNodes[p].kind == a_kind &&
                            allNodes[p].sex == a_nodeSex &&
                            (node.prerequisite & allNodes[p].bit) != 0) {
                            if (parentID == UINT32_MAX) {
                                parentID = static_cast<std::uint32_t>(p);
                            }
                            parents.push_back(
                                static_cast<std::uint32_t>(p));
                        }
                    }
                }

                const auto& text = nodeText.nodes[i];
                nlohmann::json entry;
                entry["id"] = static_cast<std::uint32_t>(i);
                entry["parentId"] = parentID;
                entry["parents"] = std::move(parents);
                if (const auto trait = OME::Bloodline::TraitForNode(node)) {
                    for (const auto& traitInfo : OME::Traits::All()) {
                        if (traitInfo.bit == trait) {
                            entry["traitName"] = traitInfo.name;
                            entry["traitDescription"] =
                                traitInfo.description;
                            break;
                        }
                    }
                }
                entry["name"] = text.name;
                entry["description"] = text.description;
                entry["cost"] = node.cost;
                entry["row"] = node.row;
                entry["slot"] = node.slot;
                entry["branch"] = node.branch;
                int branchIndex = 0;
                if (node.branch != 0) {
                    const int base = node.branch == 1 ? 1 :
                                     node.branch == 2 ? 6 :
                                     node.branch == 3 ? 11 :
                                     node.branch == 4 ? 16 : 21;
                    branchIndex = (std::clamp)(
                        static_cast<int>(node.slot) - base, 0, 4);
                }
                entry["fork"] = branchIndex == 2 ? -1 :
                                branchIndex == 3 ? 1 : 0;
                entry["branchName"] = text.branchName;
                entry["rank"] = nodeRank;
                entry["maxRank"] = node.maxRank;
                entry["unlocked"] = unlocked;
                entry["prereq"] = prereq;
                entry["skillOk"] = levelOk;
                entry["levelOk"] = levelOk;
                entry["skillName"] = text.skillName;
                entry["requiredLevel"] = gateLevel;
                entry["skillValue"] = earned;
                entry["level"] = earned;
                entry["npcGrowth"] = a_npc;
                entry["canUnlock"] = canUnlock;
                entry["canUpgrade"] = canUpgrade;
                entry["canAllocate"] = canUnlock || canUpgrade;
                entry["nextCost"] = unlocked ? 1 : node.cost;
                const auto effectIndex = static_cast<std::size_t>(
                    (std::clamp)(nodeRank, 0, 5));
                entry["effect"] = text.effects[effectIndex];
                entry["nextEffect"] = nodeRank < node.maxRank ?
                                          text.effects[static_cast<std::size_t>(
                                              (std::clamp)(nodeRank + 1, 0, 5))] :
                                          maxedText;
                entry["passive"] = static_cast<std::uint8_t>(node.passive);
                entry["passiveName"] = text.passiveName;
                nodeJson.push_back(std::move(entry));
            }
            tree["unlocked"] = unlockedNodes;
            tree["rank"] = unlockedNodes;
            tree["maxRank"] = OME::Bloodline::kSlotsPerTree;
            tree["totalRanks"] = totalRanks;
            tree["maxTotalRanks"] = maxTotalRanks;
            tree["nodes"] = std::move(nodeJson);
            return tree;
        };

        const auto managementBranchName = [&](std::uint8_t a_branch) {
            switch (static_cast<OME::Management::TreeBranch>(a_branch)) {
            case OME::Management::TreeBranch::Negotiation:
                return label("management.branch.negotiation", "Negotiation");
            case OME::Management::TreeBranch::Logistics:
                return label("management.branch.logistics", "Logistics");
            case OME::Management::TreeBranch::Reputation:
                return label("management.branch.reputation", "Reputation");
            case OME::Management::TreeBranch::Welfare:
                return label("management.branch.welfare", "Welfare");
            case OME::Management::TreeBranch::Patronage:
                return label("management.branch.patronage", "Patronage");
            default:
                return label("management.branch.root", "Root");
            }
        };
        const auto managementEffectText =
            [](const OME::Management::TreeSkillInfo& a_skill, int a_rank) {
                if (a_rank <= 0) {
                    return std::string{};
                }
                const double value =
                    static_cast<double>(a_skill.perRank) * a_rank;
                switch (a_skill.effect) {
                case OME::Management::TreeEffect::RefusalReduction:
                    return std::format("{:+.2f}% refusal chance",
                        value * 100.0);
                case OME::Management::TreeEffect::ShareBonus:
                    return std::format("{:+.2f}% player share",
                        value * 100.0);
                case OME::Management::TreeEffect::QuotaBonus:
                    return std::format("{:+.2f}% quota reward",
                        value * 100.0);
                case OME::Management::TreeEffect::PurchaseChance:
                    return std::format("{:+.2f} purchase chance points",
                        value);
                }
                return std::string{};
            };
        const auto buildManagementTree = [&]() {
            const auto skills = OME::Management::TreeSkills();
            const int points = OME::Management::ManagementPoints();
            const int earned = OME::Management::ManagementEarned();
            std::uint32_t mask = 0;
            for (const auto& skill : skills) {
                if (OME::Management::TreeRank(skill.slot) > 0) {
                    mask |= skill.bit;
                }
            }
            nlohmann::json tree;
            tree["points"] = points;
            tree["earned"] = earned;
            tree["progress"] = 0.0;
            tree["progressMax"] = 1.0;
            tree["level"] = earned;
            tree["maxNodes"] = skills.size();
            tree["npc"] = false;
            tree["managed"] = false;
            tree["kind"] = "management";
            int unlockedNodes = 0;
            int totalRanks = 0;
            int maxTotalRanks = 0;
            auto nodeJson = nlohmann::json::array();
            for (std::size_t i = 0; i < skills.size(); ++i) {
                const auto& skill = skills[i];
                const int rank = OME::Management::TreeRank(skill.slot);
                const bool unlocked = rank > 0;
                const bool prereq = skill.prerequisite == 0 ||
                    (mask & skill.prerequisite) == skill.prerequisite;
                const bool canUnlock = !unlocked && prereq &&
                    points >= skill.cost;
                const bool canUpgrade = unlocked &&
                    rank < skill.maxRank && points >= skill.cost;
                if (unlocked) {
                    ++unlockedNodes;
                }
                totalRanks += rank;
                maxTotalRanks += skill.maxRank;

                std::uint32_t parentID = UINT32_MAX;
                auto parents = nlohmann::json::array();
                if (skill.prerequisite != 0) {
                    for (std::size_t p = 0; p < skills.size(); ++p) {
                        if ((skill.prerequisite & skills[p].bit) != 0) {
                            if (parentID == UINT32_MAX) {
                                parentID = static_cast<std::uint32_t>(p);
                            }
                            parents.push_back(
                                static_cast<std::uint32_t>(p));
                        }
                    }
                }

                nlohmann::json entry;
                entry["id"] = static_cast<std::uint32_t>(i);
                entry["parentId"] = parentID;
                entry["parents"] = std::move(parents);
                entry["name"] = skill.name ? skill.name : "";
                entry["description"] =
                    skill.description ? skill.description : "";
                entry["cost"] = skill.cost;
                entry["row"] = skill.row;
                entry["slot"] = skill.slot;
                entry["branch"] = skill.branch == 0 ?
                    0 :
                    (skill.branch == static_cast<std::uint8_t>(
                         OME::Management::TreeBranch::Patronage) ?
                         10 : static_cast<std::uint8_t>(skill.branch + 4));
                entry["branchName"] =
                    managementBranchName(skill.branch);
                entry["fork"] = static_cast<int>(skill.fork);
                entry["rank"] = rank;
                entry["maxRank"] = skill.maxRank;
                entry["unlocked"] = unlocked;
                entry["prereq"] = prereq;
                entry["skillOk"] = true;
                entry["levelOk"] = true;
                entry["requiredLevel"] = 0;
                entry["skillValue"] = earned;
                entry["level"] = 0;
                entry["npcGrowth"] = false;
                entry["managementTree"] = true;
                entry["canUnlock"] = canUnlock;
                entry["canUpgrade"] = canUpgrade;
                entry["canAllocate"] = canUnlock || canUpgrade;
                entry["nextCost"] = skill.cost;
                entry["effect"] = managementEffectText(skill, rank);
                entry["nextEffect"] = rank < skill.maxRank ?
                    managementEffectText(skill, rank + 1) : std::string{};
                nodeJson.push_back(std::move(entry));
            }
            tree["unlocked"] = unlockedNodes;
            tree["rank"] = unlockedNodes;
            tree["maxRank"] = skills.size();
            tree["totalRanks"] = totalRanks;
            tree["maxTotalRanks"] = maxTotalRanks;
            tree["nodes"] = std::move(nodeJson);
            return tree;
        };

        const int femalePoints = state.exists ? state.points : 0;
        const double femaleProgress = state.exists ? state.progress : 0.0;
        const int femaleEarned = state.exists ? state.earned : 0;
        const int malePoints = state.exists ? state.semenPoints : 0;
        const double maleProgress = state.exists ? state.semenProgress : 0.0;
        const int maleEarned = state.exists ? state.semenEarned : 0;

        nlohmann::json json;
        json["bloodline"] = OME::Bloodline::KindLabel(kind);
        json["race"] = OME::Bloodline::RaceName(race);
        json["sex"] = OME::Bloodline::SexLabel(sex);
        json["uihold"] = OME::Integrations::IsDetected(
            OME::Integrations::ID::UIHOLD);
        const auto playerLocation = player ?
            OME::Management::LocationName(player) :
            std::string("Unknown");
        const auto marketCity = OME::Market::FromLocation(playerLocation);
        const auto marketNow = OME::State::CurrentGameTime();
        json["market"] = {
            { "city", OME::Market::CityName(marketCity) },
            { "price", OME::Market::PriceMultiplier(marketCity) },
            { "supply",
                OME::Market::SaturationMultiplier(marketCity, marketNow) },
            { "milkTrend",
                OME::Market::DemandTrend(marketCity, true, marketNow) },
            { "semenTrend",
                OME::Market::DemandTrend(marketCity, false, marketNow) }
        };

        const auto playerInfo = OME::Info::Build(player);
        json["player"] = {
            { "name", player->GetDisplayFullName() },
            { "portrait", OME::Portraits::DataUri(player) },
            { "portraitPending", OME::Portraits::IsPending(player->GetFormID()) },
            { "isMilkMaid", playerInfo.isMilkMaid },
            { "isPregnant", playerInfo.isPregnant },
            { "isFuta", playerInfo.isFuta },
            { "milkUnits", playerInfo.fullnessUnits },
            { "milkCapacity", playerInfo.capacityUnits },
            { "milkPercent", playerInfo.fullnessPercent },
            { "semenUnits", playerInfo.semenUnits },
            { "semenCapacity", playerInfo.semenCapacityUnits },
            { "semenPercent", playerInfo.semenPercent },
            { "addiction", playerInfo.milkAddiction },
            { "withdrawal", OME::Withdrawal::Percent(player) },
            { "speechPenalty", OME::Withdrawal::SpeechPenalty(player) },
            { "traits", playerInfo.traits },
            { "traitNames", OME::Traits::Summary(playerInfo.traits) },
            { "bloodline", OME::Bloodline::KindLabel(kind) },
            { "bloodlineKey", OME::Bloodline::KindName(kind) },
            { "race", OME::Bloodline::RaceName(race) },
            { "sex", OME::Bloodline::SexLabel(sex) },
            { "sexKey", OME::Bloodline::SexName(sex) },
            { "points", femalePoints },
            { "progress", femaleProgress },
            { "progressMax", OME::Bloodline::NextMilkPointCost(
                OME::Bloodline::EffectiveEarned(state.exists ? state.nodes : 0,
                    femalePoints, femaleEarned,
                    OME::Bloodline::NodeSex::Female)) }
        };

        constexpr std::array<OME::Market::City, 9> kCities{
            OME::Market::City::Whiterun,
            OME::Market::City::Solitude,
            OME::Market::City::Windhelm,
            OME::Market::City::Riften,
            OME::Market::City::Markarth,
            OME::Market::City::Falkreath,
            OME::Market::City::Dawnstar,
            OME::Market::City::Winterhold,
            OME::Market::City::Morthal
        };
        auto cities = nlohmann::json::array();
        for (const auto city : kCities) {
            cities.push_back({
                { "name", OME::Market::CityName(city) },
                { "price", OME::Market::PriceMultiplier(city) },
                { "supply", OME::Market::SaturationMultiplier(city, marketNow) },
                { "milkTrend", OME::Market::DemandTrend(city, true, marketNow) },
                { "semenTrend", OME::Market::DemandTrend(city, false, marketNow) },
                { "current", city == marketCity }
            });
        }
        json["cities"] = std::move(cities);

        auto traits = nlohmann::json::array();
        for (const auto& trait : OME::Traits::All()) {
            traits.push_back({
                { "name", trait.name },
                { "description", trait.description },
                { "rarity", OME::Traits::RarityName(trait.rarity) },
                { "origin", OME::Traits::OriginName(trait.origin) },
                { "race", trait.race == OME::Bloodline::Race::None ?
                              "" : OME::Bloodline::RaceName(trait.race) },
                { "bloodline", trait.bloodline == OME::Bloodline::Kind::Mortal ?
                                   "" : OME::Bloodline::KindName(trait.bloodline) },
                { "expansion", trait.bit >= (std::uint64_t{ 1 } << 30) }
            });
        }
        json["traits"] = std::move(traits);
        json["showFemale"] = showFemale;
        json["showMale"] = showMale;
        json["magelight"] = true;
        json["points"] = femalePoints;
        json["progress"] = femaleProgress;
        json["progressMax"] = OME::Bloodline::NextMilkPointCost(
            OME::Bloodline::EffectiveEarned(state.exists ? state.nodes : 0,
                femalePoints, femaleEarned, OME::Bloodline::NodeSex::Female));
        json["rank"] = 0;
        json["maxRank"] = OME::Bloodline::kSlotsPerTree;
        if (state.exists) {
            int rank = 0;
            for (const auto& node : allNodes) {
                if (node.kind == kind &&
                    node.sex == OME::Bloodline::NodeSex::Female &&
                    (state.nodes & node.bit) != 0) {
                    ++rank;
                }
            }
            json["rank"] = rank;
        }

        auto trees = nlohmann::json::object();
        if (showFemale) {
            trees["female"] = buildTree(kind,
                OME::Bloodline::NodeSex::Female,
                state.exists ? state.nodes : 0,
                state.exists ? state.ranks : 0,
                femalePoints, femaleProgress, femaleEarned, false, false,
                player);
        }
        if (showMale) {
            trees["male"] = buildTree(kind,
                OME::Bloodline::NodeSex::Male,
                state.exists ? state.maleNodes : 0,
                state.exists ? state.maleRanks : 0,
                malePoints, maleProgress, maleEarned, false, false, player);
        }
        auto managementTree = buildManagementTree();
        trees["management"] = managementTree;
        json["ui"] = {
            { "lang", OME::Locale::Language() },
            { "subtitle", label("bloodline.ui.subtitle", "Skill trees") },
            { "tabBloodline", label("bloodline.ui.tabBloodline", "Skill Trees") },
            { "tabManagement", label("bloodline.ui.tabManagement", "Management") },
            { "refresh", label("bloodline.ui.refresh", "Refresh") },
            { "close", label("bloodline.ui.close", "Close") },
            { "bloodlineLabel", label("bloodline.ui.bloodline", "Bloodline") },
            { "raceLabel", label("bloodline.ui.race", "Race") },
            { "sexLabel", label("bloodline.ui.sex", "Sex") },
            { "milkMastery", label("bloodline.ui.milkMastery", "Milk Mastery") },
            { "levelLabel", label("bloodline.ui.levelLabel", "Milk Maid level") },
            { "seedLevel", label("bloodline.ui.seedLevel", "Seed level") },
            { "seedMastery", label("bloodline.ui.seedMastery", "Seed Mastery") },
            { "pointsLabel", label("bloodline.ui.points", "Points") },
            { "milkTree", label("bloodline.ui.milkTree", "Milk tree") },
            { "seedTree", label("bloodline.ui.seedTree", "Seed tree") },
            { "managementTree", label("bloodline.ui.managementTree",
                "Management tree") },
            { "managementMastery", label("bloodline.ui.managementMastery",
                "Management Mastery") },
            { "managementTreeHint", label("bloodline.ui.managementTreeHint",
                "Spend management points earned from completed contracts.") },
            { "managementPoints", label("bloodline.ui.managementPoints",
                "Management points") },
            { "hint", label("bloodline.ui.hint",
                "Each Milk Maid level gives one point. Each tree has one root "
                "and four branches: two shared skills, a two-way fork and a "
                "capstone that needs both forks. Some fork skills also grant "
                "a trait. Rank 5 capstones ignore slowdown, guarantee dense "
                "fluid, guarantee sales or maximize extraction. The "
                "Management tab spends points earned from contracts. "
                "Changing path refunds the spent points.") },
            { "branchRoot", label("bloodline.branch.root", "Root") },
            { "branchYield", label("bloodline.branch.yield", "Yield") },
            { "branchQuality", label("bloodline.branch.quality", "Quality") },
            { "branchCommerce", label("bloodline.branch.commerce", "Commerce") },
            { "branchExtraction", label("bloodline.branch.extraction", "Extraction") },
            { "row", label("bloodline.ui.row", "Row {0} - {1}") },
            { "grantsTrait", label("bloodline.ui.grantsTrait",
                "Grants trait: {0}") },
            { "noGate", label("bloodline.ui.noGate", "no skill gate") },
            { "requires", label("bloodline.ui.requires",
                "Requires {0} {1} — current {2}") },
            { "noRequirement", label("bloodline.ui.noRequirement",
                "No vanilla skill gate") },
            { "rank", label("bloodline.ui.rank", "Rank {0} / {1}") },
            { "rankShort", label("bloodline.ui.rankShort", "Rank {0}") },
            { "notLearned", label("bloodline.effect.none", "Not learned") },
            { "now", label("bloodline.ui.now", "Now: {0}") },
            { "next", label("bloodline.ui.next", "Next: {0}") },
            { "maxRank", label("bloodline.ui.maxRank",
                "Maximum rank reached") },
            { "cost", label("bloodline.ui.cost", "Cost {0} point(s)") },
            { "upgradeCost", label("bloodline.ui.upgradeCost",
                "Upgrade 1 point") },
            { "upgradeCostN", label("bloodline.ui.upgradeCostN",
                "Upgrade {0} point(s)") },
            { "managementEarned", label("bloodline.ui.managementEarned",
                "Earned {0} points") },
            { "managementEarnedLabel", label(
                "bloodline.ui.managementEarnedLabel", "Earned") },
            { "maxed", label("bloodline.effect.max", "Maxed") },
            { "unlock", label("bloodline.ui.unlock", "Unlock") },
            { "upgrade", label("bloodline.ui.upgrade", "Upgrade") },
            { "allocate", label("bloodline.ui.allocate", "Allocate") },
            { "needPoints", label("bloodline.ui.needPoints", "Need points") },
            { "previousRequired", label("bloodline.ui.previousRequired",
                "Previous node required") },
            { "skillGate", label("bloodline.ui.skillGate", "Skill gate") },
            { "noNodes", label("bloodline.ui.noNodes",
                "No nodes for this bloodline.") },
            { "nodes", label("bloodline.ui.nodes", "nodes") },
            { "ranks", label("bloodline.ui.ranks", "ranks") },
            { "selectHint", label("bloodline.ui.selectHint",
                "Click a node to inspect it.") },
            { "passive", label("bloodline.ui.passive", "Passive") },
            { "npcTree", label("bloodline.ui.npcTree", "NPC tree") },
            { "npcPoints", label("bloodline.ui.npcPoints", "NPC points") },
            { "npcGrowth", label("bloodline.ui.npcGrowth",
                "NPC growth: skill gates are ignored; independent maids allocate automatically.") },
            { "npcManagedHint", label("bloodline.ui.npcManagedHint",
                "Managed maid: spend her points on this tree.") },
            { "npcAutoHint", label("bloodline.ui.npcAutoHint",
                "Independent maid: points are spent automatically.") },
            { "managed", label("bloodline.ui.managed", "Managed") },
            { "independent", label("bloodline.ui.independent", "Independent") },
            { "viewTree", label("bloodline.ui.viewTree", "View tree") },
            { "maidDetail", label("bloodline.ui.maidDetail", "Maid detail") },
            { "filterAll", label("bloodline.ui.filterAll", "All maids") },
            { "filterManaged", label("bloodline.ui.filterManaged", "Managed only") },
            { "managementHint", label("bloodline.ui.managementHint",
                "Your maids and the independent competition. Click a card to "
                "see her tree, branch ranks and capstones. Managed maids can "
                "spend points manually, set contract terms and post a contract "
                "at the player's current location."
            ) },            { "noMaids", label("bloodline.ui.noMaids",
                "No Milk Maids yet. Recruit one from the Manage dialogue.") },
            { "collect", label("bloodline.ui.collect", "Collect") },
            { "release", label("bloodline.ui.release", "Release") },
            { "quota", label("bloodline.ui.quota", "Quota") },
            { "roleButton", label("bloodline.ui.roleButton", "Contract") },
            { "move", label("bloodline.ui.move", "Move here") },
            { "follower", label("bloodline.ui.follower", "follower") },
            { "unassigned", label("bloodline.ui.unassigned", "Unassigned") },
            { "pendingGold", label("bloodline.ui.pendingGold",
                "{0} gold pending") },
            { "quotaLine", label("bloodline.ui.quotaLine", "quota {0}") },
            { "quotaOff", label("bloodline.ui.quotaOff", "quota off") },
            { "terms", label("bloodline.ui.terms", "Terms") },
            { "postHere", label("bloodline.ui.postHere", "Post here") },
            { "slavery", label("bloodline.ui.slavery", "Slavery") },
            { "standard", label("bloodline.ui.standard", "Standard") },
            { "refusalLine", label("bloodline.ui.refusalLine",
                "refusal {0}%") },
            { "marketLine", label("bloodline.ui.marketLine",
                "Market: {0} · price x{1} · milk demand {2} · seed demand {3}") },
            { "demandLine", label("bloodline.ui.demandLine",
                "milk {0} · seed {1}") },
            { "salesLine", label("bloodline.ui.salesLine",
                "sales {0} · morale {1}%") },
            { "traits", label("bloodline.ui.traits", "Traits: {0}") },
            { "traitsNone", label("bloodline.ui.traitsNone", "Traits: none") },
            { "noPortrait", label("bloodline.ui.noPortrait", "No portrait") },
            { "autoGrowth", label("bloodline.ui.autoGrowth", "Auto growth") },
            { "closeDetail", label("bloodline.ui.closeDetail", "Close detail") }
        };
        json["trees"] = std::move(trees);
        json["managementTree"] = std::move(managementTree);

        auto management = nlohmann::json::array();
        for (const auto& entry : OME::Management::ListAllMaids()) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(entry.formID);
            if (actor) {
                OME::NpcTree::Sync(actor);
            }
            const char* rawName = actor ? actor->GetDisplayFullName() : nullptr;
            const auto npc = OME::NpcTree::Inspect(entry.formID);
            const auto npcKind = static_cast<OME::Bloodline::Kind>(npc.path);
            auto npcSex = OME::Bloodline::PlayerSex::Female;
            if (actor) {
                npcSex = OME::Bloodline::DetectSex(actor);
            } else if (npc.male.active && !npc.female.active) {
                npcSex = OME::Bloodline::PlayerSex::Male;
            }
            const bool npcShowFemale =
                npcSex != OME::Bloodline::PlayerSex::Male;
            const bool npcShowMale =
                npcSex != OME::Bloodline::PlayerSex::Female;

            nlohmann::json maid;
            maid["formId"] = entry.formID;
            maid["name"] = rawName && *rawName ? rawName : "Unknown NPC";
            maid["location"] = entry.location.empty() ?
                                   label("bloodline.ui.unassigned", "Unassigned") :
                                   entry.location;
            const auto maidCity = OME::Market::FromLocation(
                entry.location.empty() ? "Unknown" : entry.location);
            maid["city"] = OME::Market::CityName(maidCity);
            maid["priceMultiplier"] =
                OME::Market::PriceMultiplier(maidCity);
            maid["saturation"] =
                OME::Market::SaturationMultiplier(maidCity, marketNow);
            maid["milkTrend"] =
                OME::Market::DemandTrend(maidCity, true, marketNow);
            maid["semenTrend"] =
                OME::Market::DemandTrend(maidCity, false, marketNow);
            maid["follower"] = entry.follower;
            maid["managed"] = entry.managed;
            maid["milkMaid"] = npc.milkMaid;
            maid["pendingGold"] = entry.pendingGold;
            maid["quotaLiters"] = entry.quotaLiters;
            maid["quotaSold"] = entry.quotaSold;
            maid["contractType"] = entry.contractType;
            maid["contractKind"] = entry.contractKind;
            maid["contractName"] = OME::Management::ContractKindLabel(
                static_cast<OME::Management::ContractKind>(
                    entry.contractKind));
            maid["contractTarget"] = entry.contractTarget;
            maid["contractProgress"] = entry.contractProgress;
            maid["contractDeadline"] = entry.contractDeadline;
            maid["contractReward"] = entry.contractReward;
            maid["contractRenewals"] = entry.contractRenewals;
            maid["refusalChance"] = entry.refusalChance;
            maid["vendorSkill"] = entry.vendorSkill;
            maid["morale"] = entry.morale;
            maid["withdrawal"] = OME::Withdrawal::Percent(actor);
            maid["role"] = entry.role;
            maid["roleName"] = OME::Management::RoleLabel(
                static_cast<OME::Management::Role>(entry.role));
            maid["traitNames"] = OME::Traits::Summary(entry.traits);
            maid["portrait"] = OME::Portraits::DataUri(actor);
            maid["portraitPending"] = OME::Portraits::IsPending(entry.formID);
            maid["path"] = OME::Bloodline::KindLabel(npcKind);
            maid["sex"] = OME::Bloodline::SexLabel(npcSex);
            maid["showFemale"] = npcShowFemale;
            maid["showMale"] = npcShowMale;
            maid["npc"] = true;
            auto npcTrees = nlohmann::json::object();
            if (npcShowFemale) {
                npcTrees["female"] = buildTree(npcKind,
                    OME::Bloodline::NodeSex::Female, npc.female.nodes,
                    npc.female.ranks, npc.female.points, npc.female.progress,
                    npc.female.earned, true, entry.managed, actor);
            }
            if (npcShowMale) {
                npcTrees["male"] = buildTree(npcKind,
                    OME::Bloodline::NodeSex::Male, npc.male.nodes,
                    npc.male.ranks, npc.male.points, npc.male.progress,
                    npc.male.earned, true, entry.managed, actor);
            }
            maid["trees"] = std::move(npcTrees);
            management.push_back(std::move(maid));
        }
        json["management"] = std::move(management);

        json["portraitsPending"] = OME::Portraits::HasPending();

        const auto text = json.dump();
        g_mod.v4()->InteropCall(g_view, "setState", text.c_str());
    }
}

namespace OME::Magelight
{
    bool IsAvailable()
    {
        return GetModuleHandleW(L"Magelight.dll") != nullptr;
    }

    bool IsRegistered()
    {
        return g_registered.load(std::memory_order_acquire);
    }
}

namespace OME::MagelightUI
{
    bool Register()
    {
        if (g_registered.load(std::memory_order_acquire)) {
            return true;
        }
        if (!OME::Features::SecondaryEnabled()) {
            SKSE::log::info(
                "OME: core-only install; Magelight bloodline page disabled");
            return false;
        }
        if (!OME::Magelight::IsAvailable()) {
            SKSE::log::info("OME: Magelight not installed; bloodline tree UI unavailable");
            return false;
        }
        if (!g_mod.acquire("OMilkEconomy", "OMilk Economy", 0, 10, 0)) {
            SKSE::log::warn("OME: Magelight too old/unavailable; bloodline tree UI disabled");
            return false;
        }

        const auto page = PagePath();
        if (page.empty() || !std::filesystem::exists(page)) {
            SKSE::log::error("OME: Magelight page not found: {}", page.string());
            g_mod.release();
            return false;
        }

        g_view = g_mod.createView("bloodline", page.string().c_str(),
            MAGELIGHT_API::Layer::Panel,
            {
                .fullscreen = true,
                .startVisible = false,
                .uiScale = 1.35f,
                .onDomReady = OnDomReady,
                .hibernateMs = 60000
            });
        if (!g_view) {
            SKSE::log::error("OME: Magelight refused the bloodline view: {}",
                g_mod.v4()->GetLastErrorMessage(g_mod.id()));
            g_mod.release();
            return false;
        }

        (void)g_mod.v4()->RegisterJSListenerEx(g_view, "refresh", OnRefresh, nullptr);
        (void)g_mod.v4()->RegisterJSListenerEx(g_view, "unlock", OnUnlock, nullptr);
        (void)g_mod.v4()->RegisterJSListenerEx(g_view, "manage", OnManage, nullptr);
        (void)g_mod.v4()->RegisterJSListenerEx(g_view, "close", OnClose, nullptr);
        g_mod.onEnter(g_view, OnEnter);
        (void)g_mod.listInLauncher(g_view, "OMilk Economy", nullptr, nullptr, nullptr, true);

        const bool usePrismaHud = ShouldUsePrismaHud();
        if (usePrismaHud) {
            const auto prismaPage = PrismaHudPagePath();
            if (!prismaPage.empty() && std::filesystem::exists(prismaPage)) {
                g_prisma = PRISMA_UI_API::RequestPluginAPI<
                    PRISMA_UI_API::IVPrismaUI1>();
                if (g_prisma) {
                    g_prismaHud = g_prisma->CreateView(
                        "OMilkEconomy/hud.html", OnPrismaDomReady);
                    if (g_prismaHud) {
                        g_prisma->SetOrder(g_prismaHud, 1000);
                        g_prisma->Show(g_prismaHud);
                        SKSE::log::info("OME: Prisma HUD view registered");
                        PostHudRefresh();
                    } else {
                        SKSE::log::warn("OME: PrismaUI refused the HUD view");
                    }
                } else {
                    SKSE::log::warn(
                        "OME: UIHOLD wants Prisma HUD but PrismaUI API is unavailable");
                }
            }
        }

        if (!g_prismaHud) {
            const auto hudPage = HudPagePath();
            if (OME::Config::Get().hud.iWantWidgets &&
                !hudPage.empty() && std::filesystem::exists(hudPage)) {
                g_hudView = g_mod.createView("hud", hudPage.string().c_str(),
                    MAGELIGHT_API::Layer::Popup,
                    {
                        .fullscreen = true,
                        .clickThrough = true,
                        .startVisible = true,
                        .onDomReady = OnHudDomReady
                    });
                if (g_hudView) {
                    if (auto* v4 = g_mod.v4()) {
                        (void)v4->ShowView(g_hudView, true);
                    }
                    SKSE::log::info("OME: Magelight HUD view registered");
                    PostHudRefresh();
                } else {
                    SKSE::log::warn("OME: Magelight refused the HUD view: {}",
                        g_mod.v4()->GetLastErrorMessage(g_mod.id()));
                }
            }
        }

        RebindHotkey();

        g_registered.store(true, std::memory_order_release);
        SKSE::log::info("OME: Magelight bloodline page registered (host {})",
            g_mod.v4()->hostVersion ? g_mod.v4()->hostVersion : "?");
        return true;
    }

    void Refresh()
    {
        if (g_registered.load(std::memory_order_acquire)) {
            PostRefresh();
        }
    }

    bool IsHudAvailable() noexcept
    {
        return g_hudView != 0 || g_prismaHud != 0;
    }

    void RefreshHud()
    {
        PostHudRefresh();
    }

    void SetHudVisible(bool a_visible)
    {
        g_hudVisible.store(a_visible, std::memory_order_release);
        if (g_prismaHud && g_prisma) {
            if (a_visible) {
                g_prisma->Show(g_prismaHud);
            } else {
                g_prisma->Hide(g_prismaHud);
            }
        }
        if (g_hudView) {
            if (auto* v4 = g_mod.v4()) {
                (void)v4->InteropCall(g_hudView, "setHudVisible",
                    a_visible ? "1" : "0");
            }
        }
        PostHudRefresh();
    }

    void RebindHotkey()
    {
        auto* v4 = g_mod.v4();
        if (!v4 || !g_view) {
            return;
        }
        if (g_boundHotkey != 0) {
            (void)v4->BindHotkey(g_view, 0,
                MAGELIGHT_API::kHotkeyActionUnbind);
            g_boundHotkey = 0;
        }
        const int key = (std::clamp)(
            OME::Config::Get().general.magelightHotkey, 0, 255);
        if (key == 0) {
            SKSE::log::info("OME: Magelight panel hotkey disabled");
            return;
        }
        const auto result = v4->BindHotkey(g_view,
            static_cast<std::uint32_t>(key),
            MAGELIGHT_API::kHotkeyActionToggleUIModePaused);
        if (result == MAGELIGHT_API::Result::Ok) {
            g_boundHotkey = static_cast<std::uint32_t>(key);
            SKSE::log::info("OME: Magelight panel hotkey bound to DX {}",
                key);
        } else {
            SKSE::log::warn(
                "OME: Magelight panel hotkey DX {} unavailable ({})", key,
                static_cast<int>(result));
        }
    }

    void Open()
    {
        if (!g_registered.load(std::memory_order_acquire) || !g_view) {
            return;
        }
        auto* v4 = g_mod.v4();
        if (!v4) {
            return;
        }
        const auto result = v4->RequestUIMode(
            g_view, MAGELIGHT_API::kUIModeFlagPause);
        if (result != MAGELIGHT_API::Result::Ok) {
            SKSE::log::info(
                "OME: Magelight open request failed ({})",
                static_cast<int>(result));
            return;
        }
        // The page may have been hibernated or loaded before the save; push
        // fresh state as soon as the view is requested.
        PostRefresh();
    }

    void EvalDebug(std::string_view a_script)
    {
        auto* v4 = g_mod.v4();
        if (!g_registered.load(std::memory_order_acquire) || !v4 ||
            !v4->EvalJS || !g_view || a_script.empty()) {
            SKSE::log::warn("OME: EvalDebug unavailable");
            return;
        }
        static std::string script;
        script.assign(a_script);
        const auto result = v4->EvalJS(g_view, script.c_str(),
            [](MAGELIGHT_API::ViewId, const char* a_result,
                const char* a_exception, void*) {
                SKSE::log::info("OME eval result='{}' exception='{}'",
                    a_result ? a_result : "",
                    a_exception ? a_exception : "");
            },
            nullptr);
        if (result != MAGELIGHT_API::Result::Ok) {
            SKSE::log::warn("OME: EvalJS failed ({})",
                static_cast<int>(result));
        }
    }
}



