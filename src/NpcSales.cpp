// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/NpcSales.h"

#include "OME/Arousal.h"
#include "OME/Config.h"
#include "OME/Engine.h"
#include "OME/Events.h"
#include "OME/Factions.h"
#include "OME/FluidForActor.h"
#include "OME/Items.h"
#include "OME/Locale.h"
#include "OME/Management.h"
#include "OME/Market.h"
#include "OME/NpcTree.h"
#include "OME/Quality.h"
#include "OME/State.h"
#include "OME/Traits.h"
#include "OME/Withdrawal.h"

#include <RE/A/Actor.h>
#include <RE/B/BSContainer.h>
#include <RE/I/ItemRemoveReason.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/ProcessLists.h>
#include <RE/T/TESForm.h>
#include <RE/T/TESObjectMISC.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    RE::TESObjectMISC* GoldForm()
    {
        auto* form = RE::TESForm::LookupByID(0x0000000F);
        return form ? form->As<RE::TESObjectMISC>() : nullptr;
    }

    const OME::FluidSetting* FluidSettingById(OME::Fluid a_fluid)
    {
        const auto& fluids = OME::Config::Get().economy.fluids;
        const auto  it = std::find_if(fluids.begin(), fluids.end(), [a_fluid](const auto& a_setting) {
            return a_setting.id == static_cast<int>(a_fluid);
        });
        return it != fluids.end() ? &*it : nullptr;
    }

    RE::Actor* FindBuyer(const std::vector<RE::Actor*>& a_candidates,
        RE::Actor* a_seller, int a_price, float a_radius)
    {
        if (!a_seller) {
            return nullptr;
        }
        const auto sellerPos = a_seller->GetPosition();
        const auto radiusSq = a_radius * a_radius;
        float      bestDistanceSq = radiusSq;
        RE::Actor* best = nullptr;

        for (auto* a_actor : a_candidates) {
            if (!a_actor || a_actor == a_seller || a_actor->IsDead() ||
                a_actor->IsChild()) {
                continue;
            }
            if (!a_actor->GetParentCell() ||
                a_actor->GetParentCell() != a_seller->GetParentCell()) {
                continue;
            }
            if (a_actor->GetGoldAmount() < a_price) {
                continue;
            }
            const auto distanceSq =
                (a_actor->GetPosition() - sellerPos).SqrLength();
            if (distanceSq > bestDistanceSq) {
                continue;
            }
            best = a_actor;
            bestDistanceSq = distanceSq;
        }
        return best;
    }

    struct SaleOffer
    {
        OME::Fluid fluid{ OME::Fluid::Milk };
        int         jarIndex{ 0 };
        double      units{ 0.0 };
        double      liters{ 0.0 };
        double      percent{ 0.0 };
        int         jars{ 1 };
        int         price{ 0 };
        std::uint32_t qualityTier{ 0 };
        bool        milk{ true };
        bool        dense{ false };
    };

    [[nodiscard]] bool rollPercent(double a_chance)
    {
        if (a_chance <= 0.0) {
            return false;
        }
        if (a_chance >= 100.0) {
            return true;
        }
        static std::mt19937 rng{ std::random_device{}() };
        std::uniform_real_distribution<double> dist{ 0.0, 100.0 };
        return dist(rng) < a_chance;
    }

    [[nodiscard]] double rollUnit()
    {
        static std::mt19937 rng{ std::random_device{}() };
        std::uniform_real_distribution<double> dist{ 0.0, 1.0 };
        return dist(rng);
    }

    [[nodiscard]] std::optional<SaleOffer> MakeOffer(RE::Actor* a_seller,
        const OME::State::ActorState& a_state, bool a_milk,
        double a_unitsPerLiter, double a_denseChance)
    {
        const auto& economy = OME::Config::Get().economy;
        const double capacity = a_milk ?
                                    OME::Engine::CapacityUnits(a_state.totalProducedUnits) :
                                    OME::Engine::SemenCapacityUnits(a_state.totalSemenProducedUnits);
        if (capacity <= 0.0) {
            return std::nullopt;
        }
        const double reserve = a_milk ? a_state.fullnessUnits : a_state.semenUnits;
        const double percent = reserve / capacity * 100.0;
        const int    threshold = a_milk ?
                                     economy.npcSaleThresholdPercent :
                                     economy.npcSemenSaleThresholdPercent;
        if (percent < static_cast<double>(threshold)) {
            return std::nullopt;
        }

        const double fraction = a_milk ?
                                    economy.npcSaleFractionOfFullness :
                                    economy.npcSemenSaleFractionOfFullness;
        // Reuse the state already copied for this seller instead of calling
        // Quality::ForActor(), which would look it up again.
        const auto quality = a_milk ? OME::Quality::ForMilk(a_state) :
                                      OME::Quality::ForSemen(a_state);
        const double skill01 = (std::clamp)(
            static_cast<double>(a_state.vendorSkill) / 100.0, 0.0, 1.0);
        const double quality01 = (std::clamp)(
            static_cast<double>(OME::Quality::TierIndex(quality.tier)) / 4.0,
            0.0, 1.0);
        const double merit = 0.5 * skill01 + 0.5 * quality01;
        const double skillBonus = (std::clamp)(
            economy.npcSaleSkillBonusPercent / 100.0, 0.0, 2.0);

        const double jarUnits = (std::max)(1.0, economy.jarLitersPerJar * a_unitsPerLiter);
        double units = reserve * fraction;
        int jars = static_cast<int>(std::llround(units / jarUnits));
        // Never sell a fractional jar: require at least one whole litre/jar
        // and round the offer to the nearest whole jar.
        if (jars < 1) {
            if (reserve + 1e-6 < jarUnits) {
                return std::nullopt;
            }
            jars = 1;
        }
        // Person-to-person sales scale with capacity: one jar per 5 L of
        // capacity (20 L -> 4 jars), minimum one. Better sellers (vendor skill
        // + quality) can exceed that base by up to npcSaleSkillBonusPercent.
        const auto capacityLiters =
            capacity / (std::max)(1.0, a_unitsPerLiter);
        const auto step =
            (std::max)(1.0, economy.npcSaleLitersPerExtraJar);
        const int baseMaxJars = (std::max)(1,
            static_cast<int>(std::floor(capacityLiters / step)));
        const auto floorScale = (std::clamp)(
            economy.npcSaleSkillFloorPercent / 100.0, 0.0, 1.0);
        const auto skillScale = floorScale + (1.0 - floorScale) * merit;
        const int maxJars = (std::max)(1,
            static_cast<int>(std::llround(
                static_cast<double>(baseMaxJars) * skillScale *
                (1.0 + skillBonus * merit))));
        jars = (std::min)(jars, maxJars);

        // Sale-to-sale variability. High-merit sellers vary less and stay
        // closer to their maximum; low-merit sellers can fall further.
        const double variance = (std::clamp)(
            economy.npcSaleVolumeVariancePercent / 100.0, 0.0, 0.9);
        const double cut = variance * rollUnit() * (1.0 - 0.5 * merit);
        jars = (std::max)(1,
            static_cast<int>(std::llround(
                static_cast<double>(jars) * (1.0 - cut))));
        units = static_cast<double>(jars) * jarUnits;
        if (units > reserve + 1e-6) {
            jars = static_cast<int>(std::floor(reserve / jarUnits));
            if (jars < 1) {
                return std::nullopt;
            }
            units = static_cast<double>(jars) * jarUnits;
        }

        const auto normalFluid = a_milk ?
                                     OME::FluidForActor::MilkFluid(a_seller) :
                                     OME::FluidForActor::SemenFluid(a_seller);
        const int normalJar = a_milk ?
                                  OME::FluidForActor::MilkJarIndex(a_seller) :
                                  OME::FluidForActor::SemenJarIndex(a_seller);
        // Dense jars are the normal jar family + 14 (0->14, 1..10->15..24,
        // 11->25, 12->26, 13->27).
        const bool dense = rollPercent(a_denseChance);
        const auto fluid = dense ? OME::Fluid::Dense : normalFluid;
        const int jarIndex = dense ? normalJar + 14 : normalJar;
        const auto* setting = FluidSettingById(fluid);
        if (!OME::Items::FormAt(jarIndex) || !setting) {
            return std::nullopt;
        }

        SaleOffer offer;
        offer.fluid = fluid;
        offer.jarIndex = jarIndex;
        offer.units = units;
        offer.liters = units / (std::max)(1.0, a_unitsPerLiter);
        offer.percent = percent;
        offer.jars = jars;
        offer.price = (std::max)(1, static_cast<int>(std::floor(
            static_cast<double>(OME::Engine::SaleGold(offer.liters, *setting)) *
            OME::Quality::PriceMultiplier(quality) *
            OME::Traits::SalePriceMultiplier(a_state.traits))));
        offer.qualityTier = OME::Quality::TierIndex(quality.tier);
        offer.milk = a_milk;
        offer.dense = dense;
        return offer;
    }
}

namespace OME::NpcSales
{
    void Process()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->GetParentCell() || !OME::Items::IsAvailable()) {
            return;
        }
        auto* lists = RE::ProcessLists::GetSingleton();
        if (!lists) {
            return;
        }
        auto* playerCell = player->GetParentCell();

        const auto now = OME::State::CurrentGameTime();
        const auto interval = OME::Config::Get().production.npcUpdateIntervalHours;
        static double lastCheck = -1.0;
        if (lastCheck < 0.0 || now < lastCheck) {
            lastCheck = now;
        }
        if (interval > 0.0 && now - lastCheck < interval) {
            return;
        }
        lastCheck = now;

        const auto& economy = OME::Config::Get().economy;
        auto*       gold = GoldForm();
        if (!gold) {
            return;
        }
        const double unitsPerLiter =
            static_cast<double>((std::max)(1, OME::Config::Get().production.unitsPerLiter));

        // City price and saturation are shared by every seller in the same
        // city during one process pass. Cache them per city instead of taking
        // the market lock again for each maid.
        std::array<double, 10> cityPriceMultiplier{};
        std::array<bool, 10>   cityPriceLoaded{};

        // Only active, loaded actors in the player's current cell. Collect once
        // so the seller loop and buyer search do not rescan ProcessLists per
        // seller (O(nÂ²) iterator overhead in crowded cells).
        std::vector<RE::Actor*> candidates;
        candidates.reserve(64);
        lists->ForAllActors([&](RE::Actor* a_actor) {
            if (a_actor && a_actor != player && !a_actor->IsDead() &&
                !a_actor->IsChild() && a_actor->GetParentCell() == playerCell) {
                candidates.push_back(a_actor);
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });

        for (auto* seller : candidates) {
            if (!seller || seller->IsDead() || seller->IsChild() ||
                seller->GetParentCell() != playerCell) {
                continue;
            }

            const auto sellerID = seller->GetFormID();
            OME::Management::TickQuota(sellerID, now);
            const auto state = OME::State::Find(sellerID);
            if (!state) {
                continue;
            }

            const bool futa = OME::Factions::IsFuta(seller);
            const bool male = OME::Factions::IsMale(seller);
            std::optional<SaleOffer> milkOffer;
            std::optional<SaleOffer> semenOffer;

            if (state->vendorCooldownUntil <= now && state->isMilkMaid) {
                milkOffer = MakeOffer(seller, *state, true, unitsPerLiter,
                    OME::NpcTree::MilkDenseChance(*state));
            }
            if (state->vendorSemenCooldownUntil <= now && (futa || male)) {
                semenOffer = MakeOffer(seller, *state, false, unitsPerLiter,
                    OME::NpcTree::SemenDenseChance(*state));
            }

            SaleOffer* offer = nullptr;
            if (milkOffer && semenOffer) {
                offer = semenOffer->percent >= milkOffer->percent ? &*semenOffer : &*milkOffer;
            } else if (semenOffer) {
                offer = &*semenOffer;
            } else if (milkOffer) {
                offer = &*milkOffer;
            }
            if (!offer) {
                continue;
            }

            const auto location = state->managedLocation.empty() ?
                OME::Management::LocationName(seller) :
                state->managedLocation;
            const auto city = OME::Market::FromLocation(location);
            const auto cityIndex = static_cast<std::size_t>(city);
            double priceMultiplier = 1.0;
            if (cityIndex < cityPriceMultiplier.size()) {
                if (!cityPriceLoaded[cityIndex]) {
                    cityPriceMultiplier[cityIndex] =
                        OME::Market::PriceMultiplier(city) *
                        OME::Market::SaturationMultiplier(city, now);
                    cityPriceLoaded[cityIndex] = true;
                }
                priceMultiplier = cityPriceMultiplier[cityIndex];
            } else {
                priceMultiplier = OME::Market::PriceMultiplier(city) *
                                  OME::Market::SaturationMultiplier(city, now);
            }
            if (priceMultiplier != 1.0) {
                if (milkOffer) {
                    milkOffer->price = (std::max)(1, static_cast<int>(
                        std::floor(static_cast<double>(milkOffer->price) *
                                   priceMultiplier)));
                }
                if (semenOffer) {
                    semenOffer->price = (std::max)(1, static_cast<int>(
                        std::floor(static_cast<double>(semenOffer->price) *
                                   priceMultiplier)));
                }
                if (milkOffer && semenOffer) {
                    offer = semenOffer->percent >= milkOffer->percent ?
                                &*semenOffer :
                                &*milkOffer;
                } else if (semenOffer) {
                    offer = &*semenOffer;
                } else if (milkOffer) {
                    offer = &*milkOffer;
                }
            }
            auto* buyer = FindBuyer(candidates, seller, offer->price,
                static_cast<float>(economy.npcSaleRadius));
            const auto vendorType = OME::Market::VendorTypeOf(buyer);
            const double vendorMultiplier =
                OME::Market::VendorTypePriceMultiplier(vendorType);
            if (buyer && vendorMultiplier != 1.0) {
                offer->price = (std::max)(1, static_cast<int>(std::floor(
                    static_cast<double>(offer->price) * vendorMultiplier)));
                if (buyer->GetGoldAmount() < offer->price) {
                    buyer = nullptr;
                }
            }
            const double favor = offer->milk ?
                OME::NpcTree::MilkMerchantFavor(*state) :
                OME::NpcTree::SemenMerchantFavor(*state);
            double purchaseChance = OME::Market::PurchaseChance(seller,
                buyer, *state, location, offer->milk, offer->qualityTier, now);
            // A maid in withdrawal is distracted/shaky and sells less easily.
            purchaseChance -= OME::Withdrawal::PenaltyPercent(seller);
            if (!buyer) {
                // Merchant's Favor opens abstract buyers; keep it as a bonus
                // instead of a hard guarantee so demand still matters.
                purchaseChance += favor * 0.5;
                purchaseChance += OME::Management::TreePurchaseChanceBonus();
            }
            purchaseChance = (std::clamp)(purchaseChance, 5.0, 95.0);
            const bool purchased = rollPercent(purchaseChance);
            SKSE::log::info(
                "OME: NPC purchase check {:08X}: {} chance={:.1f}% buyer={} city='{}' vendor='{}' trend={:.1f}%",
                seller->GetFormID(), offer->milk ? "milk" : "semen",
                purchaseChance, buyer ? buyer->GetName() : "abstract",
                OME::Market::CityName(city),
                OME::Market::VendorTypeName(vendorType),
                OME::Market::DemandTrend(city, offer->milk, now));
            if (!purchased) {
                OME::State::Mutate(sellerID,
                    [&](OME::State::ActorState& a_state) {
                        if (offer->milk) {
                            a_state.vendorCooldownUntil =
                                now + static_cast<double>((std::max)(1,
                                          economy.npcPurchaseFailCooldownHours));
                        } else {
                            a_state.vendorSemenCooldownUntil =
                                now + static_cast<double>((std::max)(1,
                                          economy.npcPurchaseFailCooldownHours));
                        }
                    });
                continue;
            }

            auto* jar = OME::Items::FormAt(offer->jarIndex);
            if (!jar) {
                continue;
            }

            // The seller's reserve drops 1:1 with the sold units; the lifetime
            // production anchor is not changed by a sale.
            OME::State::Mutate(sellerID, [&](OME::State::ActorState& a_state) {
                if (offer->milk) {
                    a_state.fullnessUnits = (std::max)(0.0, a_state.fullnessUnits - offer->units);
                    if (a_state.managedByPlayer &&
                        a_state.managedQuotaLiters > 0) {
                        a_state.managedQuotaSold += offer->liters;
                    }
                } else {
                    a_state.semenUnits = (std::max)(0.0, a_state.semenUnits - offer->units);
                }
                a_state.vendorSkill = (std::min)(
                    economy.npcVendorSkillMax,
                    a_state.vendorSkill + static_cast<int>(std::lround(
                        economy.npcVendorSkillGainPerSale)));
                a_state.managedMorale = (std::min)(100.0,
                    a_state.managedMorale + 0.5);
            });
            if (buyer) {
                buyer->AddObjectToContainer(jar, nullptr, offer->jars, nullptr);
                if (!buyer->DrinkPotion(jar, nullptr)) {
                    SKSE::log::warn("OME: NPC buyer {:08X} failed to drink '{}' ({} jars)",
                        buyer->GetFormID(), jar->GetName(), offer->jars);
                }
            }
            OME::Market::RecordSale(city, offer->liters, now);
            // Managed maids keep the rest of the sale; slavery contracts give
            // the player a larger cut, but the maid may refuse to hand it over
            // when collected (see Management::TryCollect).
            int playerShare = 0;
            if (state->managedByPlayer && !state->managedLocation.empty()) {
                double fraction =
                    OME::Management::PlayerShareFraction(
                        offer->qualityTier, state->traits,
                        OME::NpcTree::ShareBonus(*state) +
                            OME::Management::RoleShareBonus(*state));
                fraction = (std::min)(0.90,
                    fraction + OME::Management::ContractShareBonus(*state));
                playerShare = static_cast<int>(std::floor(
                    static_cast<double>(offer->price) * fraction));
                playerShare = (std::min)(playerShare, offer->price - 1);
                playerShare = (std::max)(0, playerShare);
            }
            const int sellerGold = offer->price - playerShare;
            if (buyer) {
                if (sellerGold > 0) {
                    (void)buyer->RemoveItem(gold, sellerGold,
                        RE::ITEM_REMOVE_REASON::kSelling, nullptr, seller);
                }
                if (playerShare > 0) {
                    (void)buyer->RemoveItem(gold, playerShare,
                        RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
                }
            } else {
                // Merchant's Favor: an abstract buyer completes the sale even
                // when no nearby NPC has the coin. The seller is paid normally.
                if (sellerGold > 0) {
                    seller->AddObjectToContainer(gold, nullptr, sellerGold, nullptr);
                }
            }
            // A successful sale always starts the vendor cooldown, not only
            // the abstract-buyer path. At ~20 L/day the refill already takes
            // ~7 h, but high-production builds must not sell every tick.
            OME::State::Mutate(sellerID,
                [&](OME::State::ActorState& a_state) {
                    if (offer->milk) {
                        a_state.vendorCooldownUntil =
                            now + static_cast<double>((std::max)(1,
                                      economy.npcSaleCooldownHours));
                    } else {
                        a_state.vendorSemenCooldownUntil =
                            now + static_cast<double>((std::max)(1,
                                      economy.npcSemenSaleCooldownHours));
                    }
                });
            if (playerShare > 0) {
                OME::State::Mutate(sellerID,
                    [playerShare](OME::State::ActorState& a_state) {
                        a_state.managedPendingGold +=
                            static_cast<double>(playerShare);
                        // New money earned: let "About my cut..." appear again.
                        a_state.managedCutTalkUntil = 0.0;
                    });
                OME::Factions::SyncCut(seller);
            }
            if (buyer) {
                OME::Arousal::Apply(buyer, offer->jarIndex, 1);
            }

            OME::Events::MilkSold sold;
            sold.actor = seller;
            sold.seller = seller;
            sold.buyer = buyer;
            sold.liters = offer->liters;
            sold.gold = offer->price;
            sold.fluid = offer->fluid;
            sold.reason = OME::Locale::Get("reason.sale");
            sold.threadId = 0;
            sold.gameTimestamp = now;
            OME::Events::Send(sold);

            OME::NpcTree::OnSale(seller, offer->milk, offer->liters,
                offer->price);
            OME::Management::OnSale(sellerID, offer->liters, offer->price,
                offer->qualityTier);

            SKSE::log::info(
                "OME: NPC {} sale '{}' -> '{}' ({:.2f} L, {} jars, {} gold, player cut {} gold, fluid {}, dense={}, abstract={})",
                offer->milk ? "milk" : "semen",
                seller->GetName(),
                buyer ? buyer->GetName() : "abstract buyer",
                offer->liters, offer->jars, offer->price, playerShare,
                static_cast<int>(offer->fluid), offer->dense, !buyer);
        }
    }

    void CatchUp(RE::Actor* a_actor, double a_deltaHours)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!a_actor || a_actor == player || a_deltaHours <= 0.0) {
            return;
        }
        const auto id = a_actor->GetFormID();
        const auto snapshot = OME::State::Find(id);
        if (!snapshot || !snapshot->isMilkMaid) {
            return;
        }
        const auto& economy = OME::Config::Get().economy;
        const double cooldown = static_cast<double>((std::max)(
            1, economy.npcSaleCooldownHours));
        const int slots = (std::min)(168,
            static_cast<int>(std::floor(a_deltaHours / cooldown)));
        if (slots <= 0) {
            return;
        }
        const auto& production = OME::Config::Get().production;
        const double unitsPerLiter = static_cast<double>((std::max)(
            1, production.unitsPerLiter));
        const auto now = OME::State::CurrentGameTime();
        const bool futa = OME::Factions::IsFuta(a_actor);
        const bool male = OME::Factions::IsMale(a_actor);
        const auto location = snapshot->managedLocation.empty() ?
            OME::Management::LocationName(a_actor) :
            snapshot->managedLocation;
        const auto city = OME::Market::FromLocation(location);
        auto* gold = GoldForm();
        if (!gold) {
            return;
        }

        OME::Management::TickQuota(id, now);
        auto state = *snapshot;
        int pendingGold = 0;
        int sales = 0;
        int lastPrice = 0;
        for (int slot = 0; slot < slots; ++slot) {
            std::optional<SaleOffer> milkOffer;
            std::optional<SaleOffer> semenOffer;
            if (state.fullnessUnits > 0.0) {
                milkOffer = MakeOffer(a_actor, state, true, unitsPerLiter,
                    OME::NpcTree::MilkDenseChance(state));
            }
            if (futa || male) {
                semenOffer = MakeOffer(a_actor, state, false, unitsPerLiter,
                    OME::NpcTree::SemenDenseChance(state));
            }
            SaleOffer* offer = nullptr;
            if (milkOffer && semenOffer) {
                offer = semenOffer->percent >= milkOffer->percent ?
                            &*semenOffer : &*milkOffer;
            } else if (semenOffer) {
                offer = &*semenOffer;
            } else if (milkOffer) {
                offer = &*milkOffer;
            }
            if (!offer) {
                break;
            }

            const double priceMultiplier =
                OME::Market::PriceMultiplier(city) *
                OME::Market::SaturationMultiplier(city, now);
            if (priceMultiplier != 1.0) {
                offer->price = (std::max)(1, static_cast<int>(std::floor(
                    static_cast<double>(offer->price) * priceMultiplier)));
            }
            double chance = OME::Market::PurchaseChance(a_actor, nullptr,
                state, location, offer->milk, offer->qualityTier, now);
            const double favor = offer->milk ?
                OME::NpcTree::MilkMerchantFavor(state) :
                OME::NpcTree::SemenMerchantFavor(state);
            chance = (std::clamp)(chance + favor * 0.5 +
                OME::Management::TreePurchaseChanceBonus(), 5.0, 95.0);
            if (!rollPercent(chance)) {
                continue;
            }

            int playerShare = 0;
            if (state.managedByPlayer && !state.managedLocation.empty()) {
                double fraction = OME::Management::PlayerShareFraction(
                    offer->qualityTier, state.traits,
                    OME::NpcTree::ShareBonus(state) +
                        OME::Management::RoleShareBonus(state));
                fraction = (std::min)(0.90,
                    fraction + OME::Management::ContractShareBonus(state));
                playerShare = static_cast<int>(std::floor(
                    static_cast<double>(offer->price) * fraction));
                playerShare = (std::min)(playerShare, offer->price - 1);
                playerShare = (std::max)(0, playerShare);
            }
            const int sellerGold = offer->price - playerShare;
            if (sellerGold > 0) {
                a_actor->AddObjectToContainer(gold, nullptr, sellerGold, nullptr);
            }
            pendingGold += playerShare;
            lastPrice = offer->price;

            if (offer->milk) {
                state.fullnessUnits = (std::max)(
                    0.0, state.fullnessUnits - offer->units);
                if (state.managedByPlayer && state.managedQuotaLiters > 0) {
                    state.managedQuotaSold += offer->liters;
                }
            } else {
                state.semenUnits = (std::max)(
                    0.0, state.semenUnits - offer->units);
            }
            state.vendorSkill = (std::min)(
                economy.npcVendorSkillMax,
                state.vendorSkill + static_cast<int>(std::lround(
                    economy.npcVendorSkillGainPerSale)));
            state.managedMorale = (std::min)(100.0,
                state.managedMorale + 0.5);
            OME::Market::RecordSale(city, offer->liters, now);
            OME::NpcTree::OnSale(a_actor, offer->milk, offer->liters,
                offer->price);
            OME::Management::OnSale(id, offer->liters, offer->price,
                offer->qualityTier);
            ++sales;
        }

        if (sales <= 0) {
            return;
        }
        OME::State::Mutate(id, [&](OME::State::ActorState& current) {
            current.fullnessUnits = state.fullnessUnits;
            current.semenUnits = state.semenUnits;
            current.vendorSkill = state.vendorSkill;
            current.managedMorale = state.managedMorale;
            current.managedQuotaSold = state.managedQuotaSold;
            current.managedPendingGold += static_cast<double>(pendingGold);
            current.vendorCooldownUntil = now + cooldown;
            current.vendorSemenCooldownUntil = now + cooldown;
            if (pendingGold > 0) {
                current.managedCutTalkUntil = 0.0;
            }
        });
        if (pendingGold > 0) {
            OME::Factions::SyncCut(a_actor);
        }
        SKSE::log::info(
            "OME: NPC catch-up {:08X} sales={} lastPrice={} pending={} city='{}'",
            id, sales, lastPrice, pendingGold,
            OME::Market::CityName(city));
    }
}



