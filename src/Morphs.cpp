// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Morphs.h"

#include "OME/AnimationBus.h"
#include "OME/Config.h"
#include "OME/Engine.h"
#include "OME/Traits.h"

#include <RE/A/Actor.h>
#include <RE/T/TESForm.h>
#include <SKSE/API.h>
#include <SKSE/Logger.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace
{
    constexpr double kPermanentLitersForFull{ 10.0 };

    struct Values
    {
        float breast{ 0.0f };
        float glutes{ 0.0f };
        float thighs{ 0.0f };
        float hips{ 0.0f };
        float waist{ 0.0f };
        float belly{ 0.0f };
        float arms{ 0.0f };
        float penis{ 0.0f };
        float testicles{ 0.0f };
        // Male/himbo muscle layer. Female/futa keep these at zero.
        float chest{ 0.0f };
        float back{ 0.0f };
        float traps{ 0.0f };

        bool operator==(const Values&) const = default;
    };

    std::mutex                             g_mutex;
    std::unordered_map<RE::FormID, Values> g_last;

    struct PendingMorph
    {
        OME::Morphs::Input input;
        bool               futa{ false };
    };

    std::mutex                                      g_queueMutex;
    std::unordered_map<RE::FormID, PendingMorph>    g_pending;
    std::unordered_set<RE::FormID>                  g_queued;

    // Morph curves are visual and change slowly. Quantizing the four inputs
    // avoids queueing an SKSE task every production tick when the target
    // values would be effectively identical (0.1 L buckets at 100 u/L).
    struct InputKey
    {
        std::int64_t fullness{ 0 };
        std::int64_t milk{ 0 };
        std::int64_t semen{ 0 };
        std::int64_t totalSemen{ 0 };

        bool operator==(const InputKey&) const = default;
    };

    std::unordered_map<RE::FormID, InputKey> g_lastQueuedKey;

    [[nodiscard]] std::int64_t quantize(double a_value)
    {
        return std::llround(a_value / 10.0);
    }

    [[nodiscard]] InputKey keyFor(const OME::Morphs::Input& a_input)
    {
        return { quantize(a_input.fullnessUnits),
            quantize(a_input.totalProducedUnits),
            quantize(a_input.semenUnits),
            quantize(a_input.totalSemenProducedUnits) };
    }

    [[nodiscard]] float clamp01(double a_value)
    {
        return static_cast<float>((std::clamp)(a_value, 0.0, 1.0));
    }
}

namespace OME::Morphs
{
    void Reset()
    {
        {
            std::lock_guard lock(g_queueMutex);
            g_pending.clear();
            g_queued.clear();
            g_lastQueuedKey.clear();
        }
        std::lock_guard lock(g_mutex);
        g_last.clear();
    }

    void Prune(const std::vector<std::uint32_t>& a_keep)
    {
        const std::unordered_set<std::uint32_t> keep(a_keep.begin(), a_keep.end());
        {
            std::lock_guard lock(g_mutex);
            for (auto it = g_last.begin(); it != g_last.end();) {
                if (keep.contains(it->first)) {
                    ++it;
                } else {
                    it = g_last.erase(it);
                }
            }
        }
        {
            std::lock_guard lock(g_queueMutex);
            for (auto it = g_lastQueuedKey.begin();
                 it != g_lastQueuedKey.end();) {
                if (keep.contains(it->first)) {
                    ++it;
                } else {
                    it = g_lastQueuedKey.erase(it);
                }
            }
        }
    }

    void QueueApply(RE::Actor* a_actor, const State::ActorState& a_state, bool a_futa)
    {
        QueueApply(a_actor,
            Input{ a_state.fullnessUnits, a_state.totalProducedUnits,
                a_state.semenUnits, a_state.totalSemenProducedUnits },
            a_futa);
    }

    void QueueApply(RE::Actor* a_actor, const Input& a_input, bool a_futa)
    {
        if (!a_actor) {
            return;
        }
        const auto id = a_actor->GetFormID();
        const auto key = keyFor(a_input);
        {
            std::lock_guard lock(g_queueMutex);
            const auto last = g_lastQueuedKey.find(id);
            if (last != g_lastQueuedKey.end() && last->second == key) {
                return;  // target values have not moved to a new bucket
            }
            g_lastQueuedKey[id] = key;
            g_pending[id] = PendingMorph{ a_input, a_futa };
            if (!g_queued.insert(id).second) {
                return;  // already queued; keep the newest snapshot only
            }
        }
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([id]() {
                PendingMorph pending;
                {
                    std::lock_guard lock(g_queueMutex);
                    const auto it = g_pending.find(id);
                    if (it == g_pending.end()) {
                        g_queued.erase(id);
                        return;
                    }
                    pending = it->second;
                    g_pending.erase(it);
                    g_queued.erase(id);
                }
                if (auto* form = RE::TESForm::LookupByID(id)) {
                    if (auto* actor = form->As<RE::Actor>()) {
                        Apply(actor, pending.input, pending.futa);
                    }
                }
            });
        } else {
            std::lock_guard lock(g_queueMutex);
            g_pending.erase(id);
            g_queued.erase(id);
            g_lastQueuedKey.erase(id);
        }
    }

    void Apply(RE::Actor* a_actor, const State::ActorState& a_state, bool a_futa)
    {
        Apply(a_actor,
            Input{ a_state.fullnessUnits, a_state.totalProducedUnits,
                a_state.semenUnits, a_state.totalSemenProducedUnits },
            a_futa);
    }

    void Apply(RE::Actor* a_actor, const Input& a_input, bool a_futa)
    {
        if (!a_actor) {
            return;
        }

        const auto& production = Config::Get().production;
        const auto unitsPerLiter =
            static_cast<double>((std::max)(1, production.unitsPerLiter));
        const auto milkLiters = a_input.totalProducedUnits / unitsPerLiter;
        const auto semenLiters = a_input.totalSemenProducedUnits / unitsPerLiter;
        const auto milkCapacity = Engine::CapacityUnits(a_input.totalProducedUnits);
        const auto semenCapacity = Engine::SemenCapacityUnits(a_input.totalSemenProducedUnits);
        const auto milkRatio = milkCapacity > 0.0 ? a_input.fullnessUnits / milkCapacity : 0.0;
        const auto semenRatio = semenCapacity > 0.0 ? a_input.semenUnits / semenCapacity : 0.0;

        // Permanent layer: 10 produced litres reaches the full curve.
        const auto permanent = clamp01(milkLiters / kPermanentLitersForFull);
        const auto semenPermanent = clamp01(semenLiters / kPermanentLitersForFull);
        const auto dynamic = clamp01(milkRatio);
        const auto semenDynamic = clamp01(semenRatio);

        // Futas produce both streams at a reduced rate. Scale the morph curves
        // by the same factor so their body changes grow more slowly, while the
        // additive ceiling (morphMax) remains unchanged.
        const auto futaScale = a_futa ?
            static_cast<float>((std::clamp)(
                production.futaProductionMultiplier, 0.0, 5.0)) :
            1.0f;
        const auto futaPermanent = permanent * futaScale;
        const auto futaSemenPermanent = semenPermanent * futaScale;
        const auto futaDynamic = dynamic * futaScale;
        const auto futaSemenDynamic = semenDynamic * futaScale;

        // OME's additive ceiling. Presets keep their own key and are added on
        // top by RaceMenu; this only caps the OME contribution. Default 2,
        // configurable up to 5.
        const auto cap = static_cast<float>(
            (std::clamp)(production.morphMax, 0.0, 5.0));

        const auto* base = a_actor->GetActorBase();
        const bool male = base && base->GetSex() == RE::SEX::kMale;

        // Genetic/mutation traits exaggerate (or shrink) the OME contribution.
        // The base curves stay unchanged; this only scales the target values.
        const auto traits = State::InspectTraits(a_actor->GetFormID());
        const auto bias = Traits::MorphBiasFor(traits.traits, a_futa);

        Values next;
        if (male) {
            // Himbo layer: semen production drives the penis/testicles and
            // the optional muscle sliders. If the male body/slider set lacks
            // a name, NiOverride simply ignores it.
            // Whole male himbo layer at half scale: chest, back, traps, arms,
            // glutes and thighs. The TNG penis/testicle size is unaffected.
            next.glutes = cap * (0.15f * futaSemenPermanent);
            next.thighs = cap * (0.15f * futaSemenPermanent);
            next.arms = cap * (0.125f * futaSemenPermanent);
            next.chest = cap * (0.25f * futaSemenPermanent);
            next.back = cap * (0.20f * futaSemenPermanent);
            next.traps = cap * (0.15f * futaSemenPermanent);
            next.penis = cap * (0.60f * futaSemenPermanent);
            next.testicles = cap * (0.50f * futaSemenPermanent + 0.30f * futaSemenDynamic);
        } else {
            // Breasts are the only female/futa morph with both layers; the
            // rest are permanent production growth for now. Body curves are
            // half the previous values; legs keep 0.25 (their coverage is
            // split across thigh/calf sliders in ApplyMorphs).
            next.breast = cap * (0.35f * futaPermanent + 0.15f * futaDynamic);
            next.glutes = cap * (0.35f * futaPermanent);
            next.thighs = cap * (0.25f * futaPermanent);
            next.hips = cap * (0.30f * futaPermanent);
            next.waist = cap * (0.15f * futaPermanent);
            next.belly = cap * (0.15f * futaPermanent);
            next.arms = cap * (0.10f * futaPermanent);
            if (a_futa) {
                next.penis = cap * (0.60f * futaSemenPermanent);
                next.testicles = cap * (0.50f * futaSemenPermanent + 0.30f * futaSemenDynamic);
            }
        }

        // Trait bias is applied before the cap check so a heavily mutated maid
        // reaches the configured OME ceiling faster without exceeding it.
        const auto applyBias = [cap](float& a_value, float a_factor) {
            a_value = (std::min)(cap, a_value * a_factor);
        };
        applyBias(next.breast, bias.breast);
        applyBias(next.glutes, bias.glutes);
        applyBias(next.thighs, bias.thighs);
        applyBias(next.hips, bias.hips);
        applyBias(next.waist, bias.waist);
        applyBias(next.belly, bias.belly);
        applyBias(next.arms, bias.arms);
        applyBias(next.penis, bias.penis);
        applyBias(next.testicles, bias.testicles);
        applyBias(next.chest, bias.muscle);
        applyBias(next.back, bias.muscle);
        applyBias(next.traps, bias.muscle);

        {
            std::lock_guard lock(g_mutex);
            const auto it = g_last.find(a_actor->GetFormID());
            if (it != g_last.end() && it->second == next) {
                return;
            }
            g_last[a_actor->GetFormID()] = next;
        }

        // The Papyrus bridge calls NiOverride from a VM context we control,
        // after this SKSE task has left the original native/event callback.
        (void)AnimationBus::ApplyMorphs(a_actor, next.breast, next.glutes,
            next.thighs, next.hips, next.waist, next.belly, next.arms,
            next.penis, next.testicles, a_futa || male, next.chest,
            next.back, next.traps);
    }
}

