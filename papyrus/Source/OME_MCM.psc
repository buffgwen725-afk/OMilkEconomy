Scriptname OME_MCM extends MCM_ConfigBase

; The MCM Helper layout lives in MCM/Config/OMilkEconomy/config.json.
; Settings are persisted in MCM/Settings/OMilkEconomy.ini and applied by the
; OME C++ bridge on load; no Papyrus settings logic is needed here.

Event OnConfigInit()
    parent.OnConfigInit()
    ModName = "OMilk Economy"
EndEvent
