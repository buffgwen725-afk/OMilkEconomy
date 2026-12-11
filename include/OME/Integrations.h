// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace OME::Integrations
{
    // Optional integrations are detected read-only at kDataLoaded. Detection
    // never reads or writes game state beyond the loaded-plugin list.
    enum class ID : std::uint8_t
    {
        OStimNPCs = 0,
        OSLAroused,
        AddictionFramework,
        SkoomaWhore,
        SLHH,
        Defeat,
        SimpleSlavery,
        SlaveTats,
        FadeTattoos,
        OninusLactis,
        OMind,
        FMR,
        OMania,
        UBE,
        SkyrimNet,
        SunHelm,
        Count
    };

    inline constexpr std::size_t Count = static_cast<std::size_t>(ID::Count);

    struct Definition
    {
        ID               id;
        std::string_view name;  // matches settings.json integrations.optionalPlugins
        std::string_view dll;   // SKSE plugin name, empty when there is no DLL
        std::string_view esp;   // loaded mod filename, empty when there is no plugin file
    };

    inline constexpr std::array<Definition, Count> Definitions{ {
        { ID::OStimNPCs, "OStimNPCs", "OStimNPCs", "OStimNPCs.esp" },
        // OSL Aroused. Do not leave SLO Aroused NG's compatibility stub
        // (OSLArousedNative.pex) overwriting OSL's real PEX.
        { ID::OSLAroused, "OSLAroused", "OSLAroused", "OSLAroused.esp" },
        { ID::AddictionFramework, "AddictionFramework", "AddictionFramework", "AddictionFramework.esm" },
        { ID::SkoomaWhore, "SkoomaWhore", "SkoomaWhoreReforged", "SkoomaWhoreReforged.esp" },
        { ID::SLHH, "SLHH", "", "SexLabHorribleHarassment.esp" },
        { ID::Defeat, "Defeat", "", "SexLabDefeat.esp" },
        { ID::SimpleSlavery, "SimpleSlavery", "", "SimpleSlavery.esp" },
        { ID::SlaveTats, "SlaveTats", "SlaveTatsNG", "" },
        { ID::FadeTattoos, "FadeTattoos", "", "FadeTattoos.esp" },
        { ID::OninusLactis, "OninusLactis", "", "OninusLactis.esp" },
        { ID::OMind, "OMind", "OMind", "OMind.esp" },
        { ID::FMR, "FMR", "", "Fertility Mode.esm" },
        { ID::OMania, "OMania", "OMania", "OMania.esp" },
        { ID::UBE, "UBE", "", "UBE_AllRace.esp" },
        { ID::SkyrimNet, "SkyrimNet", "SkyrimNet", "" },
        // Survival needs (planned: drinking milk/doses reduces SunHelm
        // thirst once its needs API is wired; detection-only for now).
        { ID::SunHelm, "SunHelm", "", "SunHelmSurvival.esp" }
    } };

    // Fills the detected[] set. Main thread only, called on kDataLoaded.
    void Detect();

    // Reconciles detected[] with the declared list in settings.json. A missing
    // declared integration disables only that block; FMR + OMania disables both
    // (P252/P257). Main thread only, called after Detect().
    void Reconcile();

    [[nodiscard]] bool IsDetected(ID a_id) noexcept;
    [[nodiscard]] bool IsActive(ID a_id) noexcept;

    // True when FMR and OMania were both detected (pregnancy conflict).
    [[nodiscard]] bool HasPregnancyConflict() noexcept;

    // True when a declared optional was missing or a conflict disabled a block.
    [[nodiscard]] bool HasDegradation() noexcept;

    [[nodiscard]] std::size_t ActiveCount() noexcept;
}
