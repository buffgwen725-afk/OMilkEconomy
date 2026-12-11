OMilkEconomy portrait fallbacks
===============================

placeholder.png is the default image shown when an NPC has no portrait yet:
Mesh Rendering Framework is disabled/unavailable, or the portrait has not
been generated. It is the only fallback shipped.

Per-NPC custom portraits (these always win):
  portraits/<FormID>.png
  portraits/portrait_<FormID>.png
  .jpg, .jpeg and .webp are also accepted.
<FormID> is the actor reference FormID (8 hex digits, upper or lower case).

Optional race/sex overrides (replace the placeholder when present):
  portraits/fallbacks/<race>_<sex>.png
  portraits/fallbacks/default_female.png
  portraits/fallbacks/default_male.png

Keys: nord, imperial, breton, redguard, altmer, bosmer, dunmer, orsimer,
khajiit, argonian, vampire, werewolf; sex: female, male.

PNG, square, any of 256x256 or 512x512. No race/sex variants ship by default;
the placeholder is the default and users can add their own files.
