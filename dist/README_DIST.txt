OMilkEconomy dist (draft, test build)
=====================================
Installed to MO2 for testing. AE load validated; the DIAL/INFO condition,
native offer/compulsion path and the adult maid reaction line were validated
in-game. VR Milk Self has a no-animation path; the rest of VR is not
validated.

FOMOD feature sets:
- **Full features (recommended/default)**: core plus the skill trees, racial
  and blood traits, and the management/quotas UI. It installs the Magelight
  page and `SKSE/Plugins/OMilkEconomy/features/secondary.enabled`. The tree is
  one root plus four branches of five slots and four optional branch
  offshoots (25 nodes per path/sex): two shared skills, a two-way fork, a
  capstone and optional single-rank offshoots that do not connect to the
  capstone, ranks 1-5,
  separate milk/seed pools, progressive point costs and refunds points when the
  bloodline path changes. Capstones are Overflow, Dense Promise, Merchant's
  Favor and Perfect Extraction; some fork skills also grant an innate trait.
- Each known maid has her own NPC tree: progress from production and sales,
  automatic allocation for independent maids and manual allocation for managed
  maids. Management shows the full roster (managed and competition), with
  optional Mesh Rendering Framework portraits (256x256 default, 512x512
  optional in the MCM) or user images from
  `Data/SKSE/Plugins/OMilkEconomy/portraits/` (`<FormID>.png`). The Full
  features component bundles a GPL-3.0 modified Mesh Rendering Framework build
  (from Live Portraits 1.3.7) so no separate MRF download is required: let
  OMilkEconomy win the `MeshRenderingFramework.dll` conflict. Source is under
  `Source/MeshRenderingFramework`; the ported outfit/body capture is under
  `Source/OMilkEconomy`. Generated portraits refresh only when the NPC's
  appearance signature changes (sidecar `<FormID>_<size>.sig`), and the old PNG
  stays visible while the new one renders. Delete the PNG and its `.sig` to
  force a refresh. If rendering is disabled or MRF is
  absent, packaged cartoon fallback portraits are used.
- Managed maids can take a contract: Dairy (+15% production), Quality (+15%
  quality) or Market (+0.05 player share, x1.25 quota bonus). Cycle it from the
  Contract button in Management.
- **Core only**: base milk/semen production, economy, dialogue, HUD, jars and
  integrations. The skill trees, traits and management actions are disabled,
  and no Magelight page is installed. Existing tree skill buffs are removed on
  load. You can switch to full features later by adding the optional component
  (page + marker). OStim is still required for Core only; the core guards keep
  the plugin inactive without it.
- UI text, the tree and Maids use `locale.ini` (en/es included; other
  languages fall back to English).
- **TABHOLD / Tween Menu Overhaul (optional)**: the package ships
  `Interface/tweenoptions/OMilkEconomy.json`, so TABHOLD and TMO show an
  "OMilk Economy" entry in the Tab/Tween menu. It sends
  `OMilkEconomy_OpenUI`, which opens the Magelight page (full features only).

Install via FOMOD zip or manually:
- OMilkEconomy.esp (28 ALCH jars: Jug of Milk / race milks / Semen / Futanari / Dense;
  each has 1-2 restoration/resistance effects, alcohol-like values 5-20. ALL are FOOD items
  (Food flag + VendorItemFoodRaw). The merchant-sale hook still restricts
  exotic jars to alchemists and Khajiit caravans; plain milk can go to any
  food vendor. The ESP also adds ten Milkmaid's cooked foods and the cure
  potion)
- Cooking pot (`CraftingCookpot`): ten Milkmaid's foods using the mod's milk or
  semen jars. Milk versions: Cheese Wheel (2x Jug of Milk), Eidar Cheese Wheel
  (2x milk + salt), Bread (milk + wheat), Potato Bread (milk + potato + wheat),
  Sweet Roll (milk + honey + wheat) and Clam Chowder (milk + clam meat + potato).
  Semen versions: Semen Bread, Semen Cheese Wheel, Semen Sweet Roll and Semen
  Clam Chowder. Futanari milk/semen variants are included. The foods restore
  health/stamina/magicka and add Milkmaid's Fortify Carry Weight, Fortify
  Stamina or Resist Frost/Magic effects; they replace the old vanilla-output
  recipes. Each food also adds a small addiction hit: +2.5% for milk foods and
  +1.0% for semen foods, less than a full milk jar because cooking tempers it.
- OMilkEconomy_DESC.ini (OPTIONAL Description Framework item cards; no dependency).
  English uses the detailed static file; es/fr/de/ru/ko/zh-CN use translated
  group descriptions synced at load and on language change.
- SunHelm Survival (OPTIONAL, runtime-detected): eating a jar lowers thirst and
  hunger; Dense restores more and semen restores less. No dependency.
- Milk VFX backends (OPTIONAL, runtime-detected): **Milk FX** (DLL-only) is
  preferred when loaded; **Oninus Lactis NG** is the fallback. OMilkEconomy.esp
  creates its own factions OME_MilkMaid (base), OME_MilkMaidFemale,
  OME_MilkMaidFuta, OME_MilkMaidMale and OME_Pregnant; C++ mirrors permanent
  Milk Maid state and FMR pregnancy into them. VFX is breast-only and
  runs for Milk Maid OR pregnant actors (female/futa; males are skipped).
  OME triggers Milk FX with `MilkFX_Spray`/`MilkFX_Spurt` ModEvents; if both
  VFX mods are installed Oninus is not called by OME. Oninus's own OStim/SexLab
  listeners are independent; disable its OStim events in its MCM if it also
  sprays during the same scene.
- Pregnancy without Milk Maid is a temporary reduced state: milk exists at half
  capacity, never grows total capacity permanently, does not sell milk. The
  conversion threshold is halved (5 normal milks -> 2.5 while pregnant); if she
  converts while pregnant, the Milk Maid status is PERMANENT and she then keeps
  the normal capacity/weight/sales behavior. If she was already a Milk Maid, she
  keeps that behavior for the whole pregnancy.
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
- Social checks (vanilla skills): dialogue and management use Speech
  (persuasion/intimidation), Sneak (deception), Illusion (insight) and
  One-Handed (athletics). The cache is refreshed on the game thread when the
  Dialogue Menu opens; the Papyrus VM thread never reads actor values. When a
  skill is unavailable, the configured `speechValue` proxy remains the fallback.
- Management (#7 first vertical): the `Manage` dialogue option only appears on
  a Milk Maid and runs a staged interaction (recruit -> assign -> collect).
  Only an actual Milk Maid can be recruited. A Speech 75 check recruits her;
  if she was converted by the deception path, the check is Speech 50 instead
  (honest and forced conversions keep 75). A freshly deceived/forced maid has a
  one-shot alternate `Manage` response asking what happened; selecting it
  clears her surprised expression and the normal management line returns next
  time. Assignment keeps a non-follower at her own current location so her AI
  route is not changed: talking again opens an approach menu gated by your
  social stats (Speech, Sneak, Speech or Illusion); every available approach
  has the same outcome (a non-follower starts working where she already is).
  Only followers may be assigned to a different location (the player's current
  one), because they can travel without a fixed AI route. Maids have no salary:
  their NPC milk/semen sales accrue the player's cut, which is 35% + 5% per
  quality tier + 0.3% per point of your best social skill, capped at 75%.
  Collect it by talking again or from Magelight > Maids (Collect / Release;
  followers also get Move here to use the player's current location; Release
  discards uncollected share). A failed recruit check triggers a 6-game-hour
  refusal cooldown; assignment does not fail.
- Milk Maid traits (#6): permanent Milk Maids roll **1-3 unique traits** on
  their first conversion from 58 weighted traits. The player rolls once too, so
  the PC is not left traitless when the Milk Maid state is gained through milk,
  a scene or a forced conversion. Traits persist per save and modify
  production, quality, the player's sale share and/or the OME morph layer;
  Magelight > Maids/Codex, `ShowMilkStatus` and the API expose them. Hovering a
  player or maid trait chip/name in Magelight opens the full trait card with
  its rarity, origin and description. The same hover works on the player's
  bloodline, race, sex and status chips: it lists the matching racial or
  bloodline traits and explains what the chip changes.
- Legendary traits and Futa Bloom: the catalog now has 58 traits, including the
  Epic werewolf **Alpha** and the Legendary tier (**Milk Goddess**,
  **Void-Touched**, **World-Mother**, **Fate-Breaker**, **Seed Sovereign**).
  Legendary traits are weight 1 and extremely rare; the player gets a small
  luck bonus toward Epic/Legendary. **Futa Bloom** now turns a female actor
  into a futa: it applies the default TNG addon (or the resolved TRX addon)
  and counts as futa for semen production, the futa faction, animations and
  morphs even if no addon is available. Rolls are shaped by race/bloodline,
  sex, body weight and the vanilla personality values (Speech,
  Aggression/Confidence, Morality/Assistance). Trait rolls read those values
  through a layout-safe guard; if the engine has not finished building the
  actor's ActorValueOwner vtable (during a load or an immediate conversion),
  the roll falls back to neutral personality and retries on the next sync
  instead of dereferencing null.
  - Production/social: Abundant +25% production/+10% milk weight; Sweet +20%
    quality/+5 consent; Fragile -15% production/+30% quality/+10 milking
    chance; Charismatic +10 share/+5 consent; Volatile +40% production/-15%
    quality/+10% addiction gain; Prized -20% production/+45% quality/+10%
    price.
  - Genetic/mutation physique: Wide-Born (hips/glutes/thighs +35%, +5% milk);
    Full-Bosomed (breasts +35%, +5% milk production, +10% milk quality);
    Hyperlactation (breasts +50%, +25% milk); Futa Bloom (latent unless futa:
    penis/testicles +70%, breasts/hips +15%, +30% semen, +10% milk production
    and +10% quality); Broodmother (belly/waist +45%, hips +15%, +15%
    pregnancy/+10% milk/+5% quality); Chimeric (all morphs +25%, +10%
    production/quality); Titan Blood (all morphs +50%, +20% production/-15%
    quality); Petite (all morphs -25%, +20% quality).
  - 64-bit expansion: Milkbound (+25% addiction gain, -15% decay, +10%
    production), Craving (+30% withdrawal, +15% production/+10% addiction
    gain), Steady (-25% addiction gain, +25% decay, -5% production), Resilient
    (-30% withdrawal, +5% production); Pear-Shaped/Hourglass/Soft-Bellied/
    Amazonian/Milky add body morphs and pregnancy, consent or production;
    Fertile/Brood add pregnancy production; Silver Tongue/Haggler/Renowned/
    Discreet/Tease improve price, purchase chance or consent. New levers:
    Freeflow (+15% extraction/+10 milking chance), Enduring (-15% milk
    weight/+10% quality), Lacadict (+15% quality/+10% addiction gain), Clean
    (-15% addiction gain/+10 consent), Taskmaster (+5 sale chance/+5 share)
    and Notorious (+15% price/-10 consent). Maxing a bloodline capstone
    permanently grants Resilient (Overflow), Milky (Dense Promise) or Silver
    Tongue (Merchant's Favor).
  - Conditions and synergies: Sanguine/Nightborn/Lupine/Moon-Touched add
    +10% quality/production at night; Wyrd-Blooded adds +5% quality at night.
    Civic Grace and Aurelian add +5% production/quality by day. Frost-Blooded
    and Hist-Blooded add +10% quality in rain/snow, Desert Endurance +10%
    production in clear weather, Ashborn +10% production when cloudy, Wild
    Communion +5% quality in clear weather and Stronghold Stock +5% production
    in rain/snow. On full moons Moon-Sugar Blood and Moon-Touched add +10%
    quality and Nightborn +5% production. Milkbound+Craving adds +5%
    production, Steady+Clean +5% quality, and Freeflow+Enduring +5% extraction.
  - Racial, **probabilistic and never forced**: Frost-Blooded (Nord), Civic
    Grace (Imperial), Wyrd-Blooded (Breton), Desert Endurance (Redguard),
    Aurelian (Altmer), Wild Communion (Bosmer), Ashborn (Dunmer), Stronghold
    Stock (Orsimer), Moon-Sugar Blood (Khajiit) and Hist-Blooded (Argonian).
    A matching race gets a much higher roll weight, but the trait can still
    fail to appear.
  - Bloodline, for vampire/werewolf NPCs: Sanguine, Nightborn and Hemophagic
    (vampire); Lupine, Moon-Touched and Feral (werewolf). The first trait pick
    is guaranteed to be one of the matching bloodline traits; the rest of the
    roll can still include racial/generic traits.
  - Physique traits scale only the OME morph contribution, so they stack with
    RaceMenu presets and never exceed `production.morphMax`. Futa Bloom is
    rolled normally but only shows when the actor is detected as futa (TNG
    female-addon keywords, any addon; SOS full faction; fallback worn genital
    addon). NPC
    maids and futa actors receive morph updates on their production tick while
    in the player's cell; other NPCs are untouched.
  - The player's own skill trees are a **Magelight UI** page (see below).
    Initial-roll/rule rerolls clear the traits so the next conversion rolls
    again; existing maids keep their old rolls until rerolled.
- Player skill trees: **Magelight > OMilk Economy** (Magelight launcher via PageUp or the in-game launcher)
  detects Mortal/Vampire/Werewolf and the player's base race. Magelight is a
  hard requirement for tree access: without it the tree is not registered and
  unlock calls are refused. The trees are only in Magelight; the MCM has no unlock buttons. Being a vampire, werewolf or mortal selects that tree
  automatically; the other paths stay inactive.
  - **Internal levels**: the Milk tree uses a per-actor **Milk Maid level** fed
    by extracted milk; the Seed tree uses a separate **Seed level** fed by
    extracted semen. Every level gives **1 point** for that tree. The UI shows
    the level, points and progress to the next level.
  - **Passives per level**: each Milk Maid level gives +1% milk production and
    +0.5% milk quality (caps +50%/+25%); Seed levels do the same for semen.
  - **Progression pacing**: each level costs 15% more than the previous one
    (configurable). A daily-extracting player reaches level 25 in roughly 54
    in-game days with no production traits, or 37 days with +50% production;
    NPC trees use a 1.25x cost multiplier. The standalone check is
    `tools/balance_progression.py`.
  - **Node gates** use the internal level, not vanilla skills: rows 2-6 require
    levels 5/10/15/20/25 (derived from the old 20/40/60/80/100 skill gates).
    Some nodes are intentionally ungated (Pack Bond, Moon Vigor, Night Court,
    War Howl).
  - **No vanilla skill coupling**: the tree no longer checks or grants
    Restoration/Alchemy/Speech/Illusion/One-Handed/Enchanting/Alteration, so
    perk overhauls and custom skill mods cannot block or duplicate tree
    progress. Node effects remain production/quality/sale-share passives.
  - Bloodline levels, nodes, ranks and points persist per save.
- Production baseline: 3 L/day (300 units) unless changed in settings.json.
- Conversion presentation: conversion uses the ZaZ Animation Pack event ZaZAPCHorFd (the same clip Milk Mod Economy uses) for 10 s (MME duration), starts Milk FX breast VFX when loaded (Oninus fallback), blocks player input (movement, fighting, sneaking; menu stays enabled so game time runs) and adds +50% relative OSL arousal. ZaZAnimationPack.esm is REQUIRED. The event is sent from the Papyrus quest script OME_AnimationControl with Debug.SendAnimationEvent; the custom OME_Conversion_Collapse clip is no longer used. The C++ timer releases controls at the end and sends IdleForceDefaultState.
- NPC <-> NPC sales (background, lazy): a tracked NPC Milk Maid at/above the
  fullness threshold sells half of her fullness to a nearby buyer (default
  radius 1500 units) with enough gold; the buyer receives and drinks the jar,
  the seller gets paid and OME_MilkSold is emitted. Futa/male sellers also sell
  semen with a separate threshold/fraction/cooldown; the buyer receives the
  correct Semen or FutanariSemen jar and OME_MilkSold reports that fluid. If no
  buyer is found, a configurable cooldown (default 6 h) is set. Sliders: NPC
  sale cooldown hours and NPC sale buyer radius in the Economy page.
- NPC -> player offers: a nearby Milk Maid with enough fullness offers milk
  every 2 h (configurable radius/minimum fullness). Futa/male NPCs with enough
  semen also offer it with a separate threshold/dose. The offer is a native
  message box with Drink / Not now. If the player's milk addiction is at or
  above the compulsion threshold (75% by default), the milk offer cannot be
  refused and the player drinks automatically. Controls are in MCM > Economy >
  Dialogue and Addiction; no DIAL/INFO content is required.
- Quality: per-actor milk and semen quality uses the lifetime extracted total
  (already persisted), with five tiers (Very low / Low / Medium / High /
  Perfect) and a configurable multiplier (default 0.75 + 0.005 per liter, cap
  1.5). The multiplier affects direct-offer/OStim potency and NPC/private sale
  prices; `GetActorContextJson(Actor)` exposes tier, label, score and
  multiplier for SkyrimNet NPC comments, plus the management/deception
  fields (`milkMaidSource`, `deceivedConversion`, `isDeceived`, `isManaged`,
  `managedLocation`, `managedPendingGold`, `isFollower`, `bestSocialSkill`,
  `recruitDc`, `managementShare`, `honestConversion`, `forcedConversion`,
  `isShocked`, `conversionMethod`, `traits`, `traitNames`, `traitDetails`,
  `bloodline`, `race`, `bloodlinePath`, `bloodlineNodes`, `bloodlinePoints`
  and `bloodlineProgress`). Stored jars keep base potency
  because the item form does not carry the producer's quality.
- Initial NPC Milk Maids (optional, default 5%, configurable): only named,
  placed adult female NPCs (the NPC record's Unique flag) that are not hostile
  to the player are eligible. Generic bandits, guards and auto-generated actors
  are skipped. The roll table is stored as
  a per-save list (id + selected) with an in-memory cache; unselected NPCs do
  not need a full actor state. Selected NPCs start as permanent Milk Maids.
  On a new game and on load the first pass scans every placed actor reference in
  the game, not only the current cell, and processes it in small game-thread
  chunks so a large load order does not stall. It logs the queued/scanned/selected
  totals; later cell loads roll newly seen actors. A 5% roll can legitimately
  select nobody in a small area; use MCM > Production > Reroll to force a new
  pass (the reroll also queues the global pass).
  By default essential/protected/teammate NPCs are also skipped; the MCM
  toggle includes them. MCM > Production has Reroll (clears random rolls only;
  manual conversions and rules survive) and per-save NPC rules: add the last
  activated NPC, add by hex FormID, or remove. Rules force a specific NPC/base
  to be a Milk Maid and bypass the protected skip.
- Lazy NPC production: the global tick only advances the player and NPCs in the
  player's current cell. Off-cell NPCs keep `lastProductionAt` and catch up in
  one predicted step when their cell loads; large catch-ups are queued and
  spread over ticks (`npcCatchupMaxPerTick`, default 2). `npcUpdateIntervalHours`
  (default 1.0, 0 = every tick) controls the NPC cadence independently from the
  player. NPC sales use the same cell/interval gate.
- Compact per-save state: actor state is keyed by FormID. On load and on cell
  changes, idle non-Maid states (male/futa semen reserves accumulated while
  visiting cells) are pruned, while Milk Maids, pregnancy data,
  addiction/consumption and cooldowns persist. Save snapshots are
  cloned to the correct save folder on every save, including named saves
  created from a clean load.
- Overfull Discomfort (optional): when milk (or, for male/futa, semen) fullness
  exceeds the slowdown threshold (75%), the "Overfull Discomfort" ability
  appears in Active Effects. It scales with the excess: temporary lower armor
  rating and max health, plus passive OSL arousal every 10 s. It is removed
  and the modifiers restored when fullness falls under the threshold.
- Milk weight: 1 L = 1 kg is applied as a temporary negative CarryWeight
  modifier and follows production/extraction.
- Milk Self bottles: the power extracts every whole litre available (1 L = 1
  bottle, 2 L = 2 bottles; the remainder stays). From 20 L of lifetime
  production each bottle independently rolls to be Dense: 5% at unlock,
  +1% per extra litre, capped at 75% (all configurable). Dense is the
  triple-potency variant and never converts instantly; conversion still comes
  from the accumulated milk consumption window.
- Milk Self loop: each bottle plays one extraction animation and then extracts
  one litre. Press/hold the configured cancel key (default Space/Jump, DX 57)
  to stop between bottles. The female and male OAR clips start already in the
  extraction pose, so the loop does not repeat the get-into-position/squat
  transition; the futa uses the existing fused clip. In VR the player stays in
  the current view: the loop skips the third-person switch and all player
  animation events, but keeps the per-bottle timing, sounds, VFX, control lock
  and the same jump/key cancel.
- Dense conversion dialogue: the old `Dense...` topic is now `Would you like
  to try this?` and only appears for non-Milk-Maids carrying a Dense jar. The
  NPC asks "What is it?" and the player chooses:
  - **Honest**: tell her it will change her (Speech 75). If she accepts,
    she drinks and converts honestly: no recruit discount and no shock line.
  - **Deceive**: lie that it is just a drink (Sneak 50). If she accepts,
    she converts by deception: shock marker, surprised expression and recruit
    DC 50.
  - If either check fails she refuses; the player can leave, **Intimidate**
    (Speech 50) or **force physically** (One-Handed 50). A successful
    force converts her with the shock marker but no recruit discount. A failed
    force can trigger an aggressive dialogue response (default 50% chance,
    configurable in MCM > Economy > Dialogue) that doubles the refusal
    cooldown; otherwise she simply says "No. Not that.".
  - 1 Dense is consumed only on a successful conversion (honest, deceived or
    forced). The next `Manage` interaction shows the one-shot "What... what
    happened to me? I feel strange..." response. Social checks use vanilla
    Speech, Sneak, Illusion and One-Handed; the fallback percentages are 50%
    honest and 60% deception/intimidation/athletics fallback rolls.
  `GetActorContextJson` exposes the conversion method, shock and management
  state to SkyrimNet.
- Dialogue backend (included): OMilkEconomyNative exposes IsMilkSource,
  GetMilkingChance/GetSaleChance, DialogueMilkingCheck,
  DialogueSellMilk/DialogueSellBestMilk, GetDenseChance/DialogueAdministerDense,
  DialogueStartMilking, IsPlayerMilkCompelled, TryPlayerCompelledMilk,
  AcceptMilkOffer/AcceptSemenOffer/AcceptFluidOffer, plus
  GetMilkMaidInfo/GetNextMilkingTime/GetMilkQuality, IsMilkReady/IsSemenReady
  and HasJar/HasDenseJar for addon UI/conditions. The plugin ships one
  low-priority "Milk" branch (OME_MilkBranch) whose children are Offer milk,
  Offer semen, Sell milk, Manage and You look unwell..., gated by the
  OME_MilkReady/OME_SemenReady/OME_HasJar/OME_HasDenseJar factions. The offer
  fragments call AcceptMilkOffer/AcceptSemenOffer(akSpeaker, 0): 0 means "use
  the configured offer dose". The native NPC-to-player message box remains as a
  fallback and does not require DIAL/INFO.
- SKSE/Plugins/OMilkEconomy.dll
- SKSE/Plugins/OMilkEconomy/settings.json  (read from Data/SKSE/Plugins/OMilkEconomy first; legacy SKSE log dir still accepted)
- SKSE/Plugins/OMilkEconomy/locale.ini     (same lookup order)
- Scripts/*.pex and Source/Scripts/*.psc
- Interface/exported/OMilkEconomy/jug-*.dds (legacy HUD icons; the Magelight/UIHOLD HUD uses inline SVG)
- OAR Milk Self clips (inert without Open Animation Replacer): female and male loop-only clips start already in the extraction pose (no setup/squat repeat); the futa uses the existing fused female-milk + male-hand clip. The universal power sends ZaZAPCHorFA (female/futa) or ZaZAPCHorMA1 (male) so OAR can replace them. In VR these clips are not played.
- Conversion still uses the ZaZ Animation Pack collapse event (ZaZAPCHorFd); Drink/Milk Other are handled by base OStim scenes directly. No Pandora/FNIS graph is installed by this mod.
  Updating from a build with the old Pandora pack: run Pandora once so 0_Master drops the removed FNIS_OMilkEconomy behavior reference.
- Checkbox (selected by default; installer choice): SkyPatcher distribution INI (inert without SkyPatcher)

Settings menu (SKSE Menu Framework; F1 by default, configurable in `SKSEMenuFramework.ini`): runtime-optional; six settings pages (General, Production, Economy, Integrations, Language, Debug). The Nordic pass increases item spacing, tints separators/headers gold and uses collapsible groups for advanced options. Market tuning lives under Economy; the city board, maids roster, skill trees and trait catalog are Magelight pages, not MCM pages. Includes the HUD widgets controls. Without SMF everything still works from settings.json.

HUD widgets (Magelight HUD view; UIHOLD-aware): three icon states (milk jug, conversion heart, semen droplet) with five fill levels each, and a number over the icon (Percent default / None / Units / Liters). Moves/scales with the X/Y/Scale sliders; relevance gate (Always / Milk Maid [default] / fullness >= X% / sellable). No bars. The conversion icon is opt-in; it shows 0-100% of the consumption window/threshold used for Milk Maid conversion. The HUD is drawn by Magelight's click-through HUD view, so it works alongside UIHOLD. Defaults: icons at 1250/45, 60% scale, only when Milk Maid, percent number. The HUD hides while menus are open (SunHelm-style) and is forced to refresh after Wait/Sleep.

Magelight UI (runtime-optional, but **required for the skill trees**): the page is installed under `Magelight/OMilkEconomy/views/panel`. Open the Magelight launcher (PageUp by default) or press the OME panel hotkey (F11 by default; change it in General > Magelight panel), choose **OMilk Economy**. It uses a Nordic-style sidebar with five pages: **Overview** (player milk/seed/addiction/withdrawal, roster summary, market pulse and traits), **Maids** (managed and independent roster, search/filter, location, pending gold, traits, daily milk-sale quota Off/5/10/20 L, Collect/Release and Move here for followers), **Skill Trees** (milk, seed and management trees), **Market** (nine-city price/supply/demand board) and **Codex** (all 58 traits with rarity, origin and effects). Gamepad: LB/RB switch pages, D-pad moves focus, A activates, B closes the detail modal and Start refreshes. Meeting a quota pays a bonus into pending gold at the next day rollover. Without Magelight the page is not registered and tree unlocks are refused; the MCM keeps only general settings.

Magelight details: opening the page enters UI mode and pushes a fresh state immediately. The hero shows the player's generated portrait when portraits are available (MRF or a user PNG), with the initial as fallback; it uses the same MRF/Live Portraits head-and-shoulders pipeline as the maids and applies the actor's FaceGen/RaceMenu face morphs with `IMesh_SetFaceMorphSource`, so sculpted faces are captured. The current expression is temporarily reset to neutral for the capture and restored afterwards, and RaceMenu overlays (lipstick, makeup, tattoos) are captured even when the third-person body is culled in first-person view. The player's runtime FaceGen tint mask (skin tone, lipstick, makeup, warpaint, e.g. HD tint-mask replacers) is also read back from the live face material and applied, so tints that have no FaceTint DDS on disk are captured. If a custom RaceMenu overlay still does not match, drop `00000014.png` (the player's FormID) into `Data/SKSE/Plugins/OMilkEconomy/portraits/` for an exact override. Hovering the Lactation, Seed, Addiction, Withdrawal, Roster or Market pulse card head opens a card with the current values and what they affect. The Skill Trees page pans by dragging an empty area or with the arrow keys after clicking it, and zooms with the mouse wheel or the gamepad triggers; nodes live in a wider 320% world with 20% vertical row spacing, so the capstone is the highest node in each branch and the optional offshoots sit on the fork row without overlapping; some fork skills also grant a trait (Abundant, Prized, Renowned, Freeflow), each branch has an optional offshoot that does not connect to the capstone: Milkbound, Sweet, Silver Tongue and Enduring. The Management tree has four optional branch offshoots (share, quota, purchase and refusal) and capstones grant their passive trait at rank 5. The Codex filter is an arrow button that opens an in-page panel with rarity, effect/origin, bloodline and race filters that combine, plus Reset filters (the old 64-bit expansion button is gone); the search box still matches names, descriptions and effects. Management skill/morale and general settings display at most two decimals.

UIHOLD (optional, runtime-detected): when **UIHOLD - UI Overhaul** is loaded, the Magelight panel and HUD switch to the Hold look. The HUD renderer follows `UIHOLD.ini` (`bHud`, `iScreenHost`): Magelight or Prisma, integrated with UIHOLD's design. UIHOLD's own SKSE Menu Framework style can theme the SMF settings menu when selected in its options. **UIHOLD - Mod settings** can edit a core subset from `MCM/Config/OMilkEconomy/config.json` (General, Production, Quality, Economy, HUD, Extraction and Integrations); values are bridged through `MCM/Settings/OMilkEconomy.ini` into `settings.json` on load and written back on save. OME ships a SkyUI/MCM Helper-style MCM quest (`OME_MCMQuest` with `OME_MCM.pex`) that is started only when **MCM Helper** or **UIHOLD - Mod settings** is loaded, so the page appears in their settings list. Without either framework the quest is not started and the SMF menu remains the settings UI; neither UIHOLD nor MCM Helper is required. The packaged `config.json` is UTF-8 without a BOM, so MCM Helper and UIHOLD parse every page instead of falling back to an error page.

Controller (XInput; works alongside Gamepad++): default chord is LB+Y Milk Self, LB+X extract, LB+B sell and LB+A manage. Offers and message boxes use Skyrim's native gamepad navigation. In the MCM, XInput feeds ImGui navigation (D-pad/A/B/LB/RB) when SMF has not already enabled its own gamepad mapping. Masks, extraction units and the semen toggle are under `controller.*` in settings.json and MCM > Integrations > Controller.

Requirements: SKSE64, Address Library, OStim >= 7.2 (REQUIRED for the OStim scene track and for Drink/Milk Other) and ZaZ Animation Pack >= 1.0 (ZaZAnimationPack.esm, REQUIRED for self milk and conversion). The FOMOD verifies OStim.esp at install time. There is no custom animation graph: Milk Self and conversion are native ZaZ events, and Drink/Milk Other use base OStim scenes directly.

Animation powers: OMilkEconomy.esp contains one universal lesser power, "OME: Milk Yourself". It is granted automatically on load and uses the ZaZ events ZaZAPCHorFA/B/C for 5 s (MME Milking_Duration). On cast the DLL checks whether the player is a futa (TNG female-addon keywords for any addon, SOS full faction, or fallback worn genital addon) or male; futa/male use the matching male/penis animation set and the TNG erection events, and receive their semen jar when the reserve is full. A female only plays the milk animation. Drink Self, Drink Other, Milk Other and all male actions are removed; those interactions are handled by OStim scenes. Milk FX breast VFX is triggered on self milk when loaded (Oninus fallback).
Dialogue path: the plugin ships the OME_MilkBranch top-level branch and the
OME_MilkTopic parent ("Milk", priority 10). The branch children are Offer milk,
Offer semen, Sell milk, Manage and You look unwell..., each with its own INFO/TIF
fragment: TIF__0100357C (milk offer), OME_TIF_OfferSemen, OME_TIF_SellMilk,
OME_TIF_Status (Manage) and OME_TIF_Dense (the Dense help trick). Only
applicable children appear: Offer milk uses OME_MilkReady; Offer semen uses
OME_SemenReady; Sell milk uses OME_HasJar; You look unwell... uses
OME_HasDenseJar and excludes Milk Maids; Manage requires OME_MilkMaid. After
the Dense trick, the one-shot OME_ShockInfo response replaces the normal
Manage line until selected. Children never receive the interactive
Milk/Manage/Work topics or the adult-only Futa/Dense reactions; only the
non-adult reaction topics remain available for them. The maid, futa and dense
reaction INFOs bind to the current adult NPC, so selecting them plays the NPC
line instead of closing silently. The Milk parent now links to its
suboptions (Offer milk, Offer semen, Sell milk, Manage, Dense), and the
"You can smell it on me" maid reaction opens the same milk submenu. No voice file is required when Fuz Ro D-oh is installed. The OStim
producer converts base OStim nipple-sucking/breastfeeding/milking actions
into milk/semen doses; OME no longer ships its own wrapper scenes.
The start-game-enabled quest 0x3560 hosts the
OME_AnimationControl Papyrus script used by Milk Self, conversion and the
dialogue scene helper.

Optional integrations (FOMOD): no optional integration ships its own installer files; the core package includes the Papyrus natives and the OStim bridge.

- Addiction (internal): OME tracks milk addiction 0-100 itself; no external addiction mod is required. Gains use addiction.gainMultiplier (default 1.1: normal 1 L = 11%, Dense 1 L = 33%) and decay lazily by addiction.decayPercentPerDay (default 5 percentage points per game day). High addiction enables player compulsion; withdrawal penalizes Speech and sale/milking checks until milk is drunk or addiction decays to zero. A buyer's milk addiction adds up to economy.addictionSaleBonusPercent points to the dialogue sale chance. Sliders in MCM > Economy > Addiction.
- Fill Her Up (OPTIONAL, runtime-detected): reads sr_inflateQuest.GetTotalCum(Actor) per actor (player and NPC producers) and applies the configured retention production bonus to that actor's milk/semen output (economy.fhuBoostPerUnit, fhuMaxBoostPercent). Boost sliders in MCM > Economy > Fill Her Up; the per-actor poll cadence is integrations.fhuPollSeconds (default 60 s, slider in MCM > Integrations, clamp 2-300) and OStim orgasms force an immediate refresh for that actor.
Automatic runtime integrations (no installer choice; declared in settings.json integrations.optionalPlugins, active only when the mod is also detected at load; an absent mod disables only its own block): OStimNPCs, OSLAroused, OninusLactis, Milk FX (DLL-only module check), FMR, UBE, SkyrimNet, SunHelm, FHU, UIHOLD (UI theme). Futa anatomy is detected independently of the penis addon: TNG female-addon keywords first, then TNG's own `GetActorAddon` when the visible slot-52 cover hides the addon, then the SOS full schlongified faction, then the worn genital addon form/name.

OStim producer: direct nipple sucking/breastfeeding/milking actions (suckingnipples/suckingnipple/breastfeeding/milk/milking) plus blowjob/deepthroating/penilelicking/testicularlicking/rubbingpenisagainstface doses, and non-penetrative semen-jar extraction for handjob/grindingpenis/boobjob/buttjob/thighjob/footjob/tailjob/malemasturbation at the penis owner's orgasm. C++ dedup/cooldown/scaling via settings.json economy.ostim*.

Addon API (for other modders; OMilkEconomy ships no armor/machine items). Full ABI v2 notes are in docs/ADDON_API.md and docs/OMilkEconomyApi.h inside this package:
- Papyrus: OMilkEconomyNative.ExtractMilk(Actor source, Float units, String cause) / ExtractSemen(...) -> units actually extracted; IsWearingExtractionArmor(Actor, Int fluid), HasExtractionKeyword(ObjectReference, Int fluid), ExtractFromArmor(Actor, Float, Int, String); IsMilkMaid(Actor); IsMilkSource(Actor); GetFullnessUnits/GetSemenUnits; GetMilkCapacityUnits/GetSemenCapacityUnits; GetMilkAddiction/SetMilkAddiction; GetProductionMultiplier/GetProductionRatePerDay; GetMilkMaidInfo(Actor) -> 31-float snapshot; GetNextMilkingTime/GetMilkQuality/GetSemenQuality; GetMilkQualityTier/GetSemenQualityTier; GetMilkQualityScore/GetSemenQualityScore; GetMilkQualityLabel/GetSemenQualityLabel; GetMilkQualityComment/GetSemenQualityComment; IsMilkReady/IsSemenReady; HasJar/HasDenseJar; ForceMilkMaid(Actor); GetActorContextJson(Actor) for on-demand JSON context.
- Economy: OMilkEconomyNative.SellMilkJar(Actor buyer, Form jar, Int count), SellBestMilkJar(Actor buyer), GetMilkJarPrice(Actor buyer, Form jar, Int count). Private player->NPC sale: the buyer receives and drinks the jars, pays a base sell price (Speech scaling pending) and ONE OME_MilkSold is published. Exotic jars only accept alchemist/Khajiit caravan buyers.
- C exports from OMilkEconomy.dll (GetProcAddress, no link dependency): OME_GetApiVersion() -> 2; OME_ExtractMilk(Actor*, double, const char*); OME_ExtractSemen(Actor*, double, const char*); OME_IsWearingExtractionArmor(Actor*, int fluid); OME_HasExtractionKeyword(TESObjectREFR*, int fluid); OME_ExtractFromArmor(Actor*, double, int fluid, const char*); OME_AddDose(Actor*, double, int fluid); OME_ForceMilkMaid(Actor*, const char*); OME_IsMilkMaid/IsMilkSource; GetFullnessUnits/GetSemenUnits; GetCapacityUnits/GetSemenCapacityUnits; GetMilkAddiction/SetMilkAddiction; GetProductionMultiplier/GetProductionRatePerDay; OME_GetMilkMaidInfo(Actor*, OME_MilkMaidInfo*); OME_GetNextMilkingTime; OME_GetMilkQuality/OME_GetSemenQuality; OME_GetMilkQualityTier/OME_GetSemenQualityTier; OME_GetMilkQualityScore/OME_GetSemenQualityScore; OME_IsMilkReady/IsSemenReady; OME_HasJar/HasDenseJar; OME_AcceptMilkOffer/OME_AcceptSemenOffer/OME_AcceptFluidOffer; player offer/compulsion helpers. OME_Fluid: milk=0, dense=1, futanari milk=2, futanari semen=3, semen=4. New ModCallback events: OME_SemenExtracted, OME_MilkOffer, OME_MilkRefused and OME_MilkMaidAssigned; the offer/refusal payloads include the fluid.
- Extraction drains at most the source's current fullness/semen, credits it to lifetime totals (capacity growth) and publishes OME_MilkExtracted or OME_SemenExtracted (JSON payload: cause, unitsRequested, unitsExtracted) exactly once per call. The addon owns the item, pacing and visuals; extraction never feeds the source (no consumption window, no addiction, no conversion). Main thread only. Armor/machine mods can call the explicit API or attach OME_ExtractionMilkKeyword / OME_ExtractionSemenKeyword; `extraction.milkKeywords`/`semenKeywords` accept custom EditorIDs. Auto armor extraction is opt-in (`extraction.armorAutoEnabled`, off by default).

