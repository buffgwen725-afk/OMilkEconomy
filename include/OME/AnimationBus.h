// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace RE
{
    class Actor;
}

namespace OME::AnimationBus
{
    // Papyrus bridge (OME_AnimationControl on the OME dialogue quest). The
    // script performs the MME sequence: ForceThirdPerson, DisablePlayerControls,
    // Utility.Wait and Debug.SendAnimationEvent from the VM.
    bool PlayConversion();
    bool PlayConversionEffect();
    bool QueueConversion();
    bool PlayConversionNow();
    // Re-registers the quest update and restocks the cleansing tome on load.
    bool InitializeQuest();
    bool PreloadConversion();
    // Starts the OStim milking scene after a successful dialogue check. The
    // source is the actor being milked; the other actor suckles.
    bool StartMilkingScene(RE::Actor* a_target, bool a_playerIsSource);
    // Loops one self-milk animation per bottle until the reserve is empty or
    // the cancel key is pressed. The script calls ExtractMilkSelfBottle after
    // each animation. a_skipAnimation is used on VR: no third-person switch
    // and no animation events, but the same loop, sounds, VFX and cancel key.
    bool PlayMilkSelfSequence(const char* a_event, bool a_semenVfx, bool a_male,
        int a_cancelKey, bool a_skipAnimation = false);
    bool PlayAction(RE::Actor* a_actor, const char* a_event);
    bool PlaySelf(const char* a_event);
    bool PlayPair(RE::Actor* a_target, const char* a_playerEvent, const char* a_targetEvent);
    bool PlaySelfTimed(const char* a_event, float a_seconds, bool a_semenVfx = false,
        bool a_male = false);
    bool PlayMoan(RE::Actor* a_actor, bool a_climax = false);
    bool ApplyMorphs(RE::Actor* a_actor, float a_breast, float a_glutes,
        float a_thighs, float a_hips, float a_waist, float a_belly,
        float a_arms, float a_penis, float a_testicles, bool a_futa,
        float a_chest = 0.0f, float a_back = 0.0f, float a_traps = 0.0f);
    bool ResetPresentation(RE::Actor* a_actor);
}
