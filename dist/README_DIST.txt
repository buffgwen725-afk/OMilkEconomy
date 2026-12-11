OMilkEconomy dist (draft, test build)
=====================================
Not installed to MO2/game by agent. In-game AE/VR validation pending.

Install via FOMOD zip or manually:
- OMilkEconomy.esp (28 ALCH jars: Jug of Milk / race milks / Semen / Futanari / Dense;
  each has 1-2 restoration/resistance effects, alcohol-like values 5-20. ALL are FOOD items
  (Food flag + VendorItemFoodRaw). The merchant-sale hook still restricts
  exotic jars to alchemists and Khajiit caravans; plain milk can go to any
  food vendor)
- OMilkEconomy_DESC.ini (OPTIONAL Description Framework item cards; no dependency).
  English uses the detailed static file; es/fr/de/ru/ko/zh-CN use translated
  group descriptions synced at load and on language change.
- SunHelm Survival (OPTIONAL, runtime-detected): eating a jar lowers thirst and
  hunger; Dense restores more and semen restores less. No dependency.
- OSL Aroused (OPTIONAL, runtime-detected): consuming a jar calls
  OSLArousedNative.ModifyArousal (+8 to +20 by item tier); also applied to an
  NPC buyer when the private sale makes them drink. No dependency. IMPORTANT:
  disable SLO Aroused NG; its compatibility stub can overwrite OSL's
  OSLArousedNative.pex and hide ModifyArousal.
- Drinking animation (OPTIONAL, SunHelm detected): OMilkEconomy triggers the
  same standing/chair drink idle itself before consumption. The SunHelm /
  Water-Borne detector only animates items in its own drink lists, so this
  keeps our food jars animated without changing SunHelm's thirst values.
  First-person standing is skipped to match the detector. Inert without SunHelm.
- Production baseline: 3 L/day (300 units) unless changed in settings.json.
- NPC <-> NPC sales (background, lazy): a tracked NPC Milk Maid at/above the
  fullness threshold sells half of her fullness to a nearby buyer (default
  radius 1500 units) with enough gold; the buyer receives and drinks the jar,
  the seller gets paid and OME_MilkSold is emitted. If no buyer is found, a
  configurable cooldown (default 6 h) is set. Sliders: NPC sale cooldown hours
  and NPC sale buyer radius in the Economy page.
- SKSE/Plugins/OMilkEconomy.dll
- SKSE/Plugins/OMilkEconomy/settings.json  (read from Data/SKSE/Plugins/OMilkEconomy first; legacy SKSE log dir still accepted)
- SKSE/Plugins/OMilkEconomy/locale.ini     (same lookup order)
- Scripts/*.pex and Source/Scripts/*.psc
- Interface/exported/OMilkEconomy/jug-*.dds (HUD widget icons; inert without iWant Widgets)
- Checkbox (recommended): SKSE/Plugins/OStim/scenes/OMilkEconomy/* (OStim wrappers, reuse existing anims; no HKX)
- Checkbox (selected by default; installer choice): meshes/actors/character/animations/OpenAnimationReplacer/OMilkEconomy_* (disabled placeholders, no HKX)
- Checkbox (selected by default; installer choice): Nordic UI style patch (SKSE/Plugins/OMilkEconomy/style-nordic.txt; installer-time choice only, never auto-detected)
- Checkbox (selected by default; installer choice): SkyPatcher distribution INI (inert without SkyPatcher)

Settings menu (SKSE Menu Framework, F1): runtime-optional; six pages (General, Production, Economy, Integrations, Language, Debug). Includes the HUD widgets controls. Without SMF everything still works from settings.json.

HUD widgets (iWant Widgets, runtime-optional): jug icon (5 discrete states, default) or bars; moves/scales with the X/Y/Scale sliders; relevance gate (Always / Milk Maid [default] / fullness >= X% / sellable); optional overlay text (None default / Percent / Units / Liters) over bars and centered in the jug (dark gray). Defaults: jug icon at 1250/45, 40% scale, only when Milk Maid, no overlay text.

Requirements: SKSE64, Address Library, OStim >= 7.2 (REQUIRED), Open Animation Replacer (REQUIRED). The FOMOD verifies OStim.esp at install time; OAR ships DLL-only and is enforced by the runtime guard, which blocks the core and raises a critical message if either requirement is missing (MO2's FOMOD engine cannot check DLL files by default).

Optional integrations (FOMOD): the OMania push bridge scripts are a checkbox; unchecking skips Scripts/OME_OManiaPush.pex safely (the bridge stays disarmed without OMania anyway).

Automatic runtime integrations (no installer choice; declared in settings.json integrations.optionalPlugins, active only when the mod is also detected at load; an absent mod disables only its own block): OStimNPCs, OSLAroused, AddictionFramework, SkoomaWhore, SLHH, Defeat, SimpleSlavery, SlaveTats (SlaveTatsNG), FadeTattoos, OninusLactis, OMind, FMR, OMania, UBE, SkyrimNet, SunHelm. FMR and OMania are mutually exclusive pregnancy sources (disableBoth).

OStim producer: only direct nipple sucking/breastfeeding/milking actions (suckingnipples/suckingnipple/breastfeeding/milk/milking), drinker!=source. C++ dedup/cooldown/scaling via settings.json economy.ostim*.
OMania: push-only bridge; no C++ VM-wait fallback. Missing PEX/Papyrus => safe/false until push.

Addon API (for other modders; OMilkEconomy ships no armor/machine items):
- Papyrus: OMilkEconomyNative.ExtractMilk(Actor source, Float units, String cause) -> units actually extracted; IsMilkMaid(Actor); GetFullnessUnits(Actor).
- Economy: OMilkEconomyNative.SellMilkJar(Actor buyer, Form jar, Int count), SellBestMilkJar(Actor buyer), GetMilkJarPrice(Actor buyer, Form jar, Int count). Private player->NPC sale: the buyer receives and drinks the jars, pays a base sell price (Speech scaling pending) and ONE OME_MilkSold is published. Exotic jars only accept alchemist/Khajiit caravan buyers.
- C exports from OMilkEconomy.dll (GetProcAddress, no link dependency): OME_GetApiVersion() -> 1; OME_ExtractMilk(Actor*, double, const char*); OME_IsMilkMaid(Actor*); OME_GetFullnessUnits(Actor*).
- Extraction drains at most the source's current fullness, credits it to total production (capacity growth) and publishes the OME_MilkExtracted event (JSON payload: cause, unitsRequested, unitsExtracted) exactly once per call. The addon owns the item, pacing and visuals; extraction never feeds the source (no consumption window, no addiction, no conversion). Main thread only.
