param(
    [Parameter(Mandatory = $true)]
    [string]$HearthFires,
    [string]$OutEsp = "",
    [string]$BaseEdid = "BYOHFoodMilk",
    [uint32]$FirstFormId = 0x3534
)
$ErrorActionPreference = "Stop"
if (-not $OutEsp) {
    $OutEsp = Join-Path (Split-Path $PSScriptRoot -Parent) "dist\OMilkEconomy.esp"
}

function Read-ZlibRecord([byte[]]$data) {
    $ms = New-Object System.IO.MemoryStream
    $ms.Write($data, 4, $data.Length - 4)
    $ms.Position = 2
    $ds = New-Object System.IO.Compression.DeflateStream($ms, [System.IO.Compression.CompressionMode]::Decompress)
    $out = New-Object System.IO.MemoryStream
    $ds.CopyTo($out); $ds.Dispose()
    return , ($out.ToArray())
}
function Parse-Subs([byte[]]$data) {
    $subs = New-Object System.Collections.Generic.List[object]
    $i = 0
    while ($i + 6 -le $data.Length) {
        $sig = [System.Text.Encoding]::ASCII.GetString($data, $i, 4)
        $sz = [BitConverter]::ToUInt16($data, $i + 4)
        $i += 6
        if ($i + $sz -gt $data.Length) { break }
        $subs.Add([pscustomobject]@{ Sig = $sig; Data = $data[$i..($i + $sz - 1)] })
        $i += $sz
    }
    return , $subs
}

# --- 1) Locate BYOHFoodMilk in HearthFires.esm (iterative group walk) ---
$b = [System.IO.File]::ReadAllBytes($HearthFires)
$i = 0
$stack = New-Object System.Collections.Generic.Stack[long]
$stack.Push([long]$b.Length)
$tmpl = $null
while ($stack.Count -gt 0 -and -not $tmpl) {
    $end = $stack.Peek()
    if ($i -ge $end) { [void]$stack.Pop(); continue }
    $sig = [System.Text.Encoding]::ASCII.GetString($b, $i, 4)
    $size = [BitConverter]::ToUInt32($b, $i + 4)
    if ($sig -eq 'GRUP') {
        $gEnd = $i + $size
        if ($gEnd -gt $end -or $gEnd -le $i) { $gEnd = $end }
        $stack.Push($gEnd); $i += 24
    }
    elseif ($sig -eq 'TES4') { $i += 24 + $size }
    else {
        $flags = [BitConverter]::ToUInt32($b, $i + 8)
        $data = $b[($i + 24)..($i + 23 + $size)]
        if ($flags -band 0x40000) { try { $data = Read-ZlibRecord $data } catch { $i += 24 + $size; continue } }
        $subs = Parse-Subs $data
        $edid = ''
        foreach ($s in $subs) { if ($s.Sig -eq 'EDID') { $edid = ([System.Text.Encoding]::ASCII.GetString($s.Data)) -replace "`0", '' } }
        if ($edid -eq $BaseEdid) { $tmpl = [pscustomobject]@{ Sig = $sig; Subs = $subs } }
        $i += 24 + $size
    }
}
if (-not $tmpl) { throw "Template $BaseEdid not found" }
if ($tmpl.Sig -ne 'ALCH') { throw "Unexpected template signature $($tmpl.Sig)" }
"Template ${BaseEdid}: $(($tmpl.Subs | ForEach-Object { $_.Sig }) -join ',')"

# --- 2) Matrix -------------------------------------------------------------
# 2026-12-01 user decision: ALL 28 jars are FOOD items (Food flag +
# VendorItemFoodRaw). The exotic/merchant split is enforced by the C++ sale
# hook instead of the item keyword. The POTION aliases are kept so the matrix
# below stays readable, but they resolve to the same food values.
$KW_FOOD = 0x000A0E56    # VendorItemFoodRaw
$KW_POTION = 0x000A0E56  # all food now
# ENIT flags: bit 0 = NoAutoCalc (keeps our explicit value), bit 1 = Food.
$FLAGS_FOOD = 0x3        # all items food now
$FLAGS_POTION = 0x3      # all food now

function Fx([uint32]$form, [single]$mag, [uint32]$dur = 0) {
    return [pscustomobject]@{ Form = $form; Mag = $mag; Dur = $dur }
}
function Item([string]$edid, [string]$name, [uint32]$value, [uint32]$kw, [uint32]$flags, [object[]]$effects) {
    return [pscustomobject]@{
        Edid = $edid; Name = $name; Value = $value; Keyword = $kw; Flags = $flags; Effects = $effects
    }
}

# Race names are also the FormID order used by src/Items.cpp (indices 1..10).
$races = @('Nord', 'Imperial', 'Breton', 'Redguard', 'Altmer', 'Bosmer', 'Dunmer', 'Orsimer', 'Argonian', 'Khajiit')
$raceFx = @{
    'Nord'     = @{ Form = 0x0003EAEB; Mag = 15; Dur = 60 } # Resist Frost
    'Imperial' = @{ Form = 0x000D6947; Mag = 10; Dur = 60 } # Fortify Persuasion
    'Breton'   = @{ Form = 0x000039E51; Mag = 15; Dur = 60 } # Resist Magic
    'Redguard' = @{ Form = 0x0003EAF9; Mag = 10; Dur = 60 } # Fortify Stamina
    'Altmer'   = @{ Form = 0x0003EB17; Mag = 10; Dur = 0 }  # Restore Magicka
    'Bosmer'   = @{ Form = 0x00090041; Mag = 15; Dur = 60 } # Resist Poison
    'Dunmer'   = @{ Form = 0x0003EAEA; Mag = 15; Dur = 60 } # Resist Fire
    'Orsimer'  = @{ Form = 0x0003EB01; Mag = 10; Dur = 60 } # Fortify Carry Weight
    'Argonian' = @{ Form = 0x000E40D3; Mag = 20; Dur = 60 } # AbResistDisease
    'Khajiit'  = @{ Form = 0x0003EB22; Mag = 10; Dur = 60 } # Fortify Sneak
}
# Alcohol-like pricing (2026-12-01): ale/mead 5, wine 7, Alto Wine 12,
# Honningbrew 20. Base milk/seed sit at ale level; Dense is the premium tier.
$racePrice = @{
    'Nord' = 5; 'Imperial' = 5; 'Breton' = 5; 'Redguard' = 5
    'Altmer' = 6; 'Bosmer' = 6; 'Dunmer' = 6; 'Orsimer' = 6
    'Argonian' = 7; 'Khajiit' = 7
}
$raceDensePrice = @{
    'Nord' = 12; 'Imperial' = 12; 'Breton' = 12; 'Redguard' = 12
    'Altmer' = 14; 'Bosmer' = 14; 'Dunmer' = 14; 'Orsimer' = 14
    'Argonian' = 16; 'Khajiit' = 16
}

$items = New-Object System.Collections.Generic.List[object]
$items.Add((Item 'OME_JarMilk' 'Jug of Milk' 5 $KW_FOOD $FLAGS_FOOD @( (Fx 0x000F33CB 5) )))
foreach ($r in $races) {
    $fx = $raceFx[$r]
    $items.Add((Item "OME_Jar${r}Milk" "Jug of $r Milk" $racePrice[$r] $KW_FOOD $FLAGS_FOOD @( (Fx 0x000F33CB 5), (Fx $fx.Form $fx.Mag $fx.Dur) )))
}
$items.Add((Item 'OME_JarSemen' 'Jug of Semen' 5 $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CC 10) )))
$items.Add((Item 'OME_JarFutanariMilk' 'Jug of Futanari Milk' 8 $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CB 5), (Fx 0x0003EB17 5) )))
$items.Add((Item 'OME_JarFutanariSemen' 'Jug of Futanari Semen' 10 $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CB 5), (Fx 0x000F33CC 10) )))
$items.Add((Item 'OME_JarDenseMilk' 'Jug of Dense Milk' 12 $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CB 15) )))
foreach ($r in $races) {
    $fx = $raceFx[$r]
    $denseMag = if ($fx.Mag -gt 0) { 20 } else { 0 }
    $items.Add((Item "OME_JarDense${r}Milk" "Jug of Dense $r Milk" $raceDensePrice[$r] $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CB 15), (Fx $fx.Form $denseMag $fx.Dur) )))
}
$items.Add((Item 'OME_JarDenseSemen' 'Jug of Dense Semen' 12 $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CC 30) )))
$items.Add((Item 'OME_JarDenseFutanariMilk' 'Jug of Dense Futanari Milk' 18 $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CB 15), (Fx 0x0003EB17 15) )))
$items.Add((Item 'OME_JarDenseFutanariSemen' 'Jug of Dense Futanari Semen' 20 $KW_POTION $FLAGS_POTION @( (Fx 0x000F33CB 15), (Fx 0x000F33CC 30) )))

# --- 3) Build ESP (record = full clone of the vanilla subrecords) ---
function ZString([string]$s) { return , ([System.Text.Encoding]::ASCII.GetBytes($s + [char]0)) }
function Sub([string]$sig, [byte[]]$payload) {
    $ms = New-Object System.IO.MemoryStream
    $w = New-Object System.IO.BinaryWriter($ms)
    $w.Write([System.Text.Encoding]::ASCII.GetBytes($sig))
    $w.Write([uint16]$payload.Length)
    $w.Write($payload)
    $w.Flush()
    return , ($ms.ToArray())
}

# One universal lesser power for Milk Self. They use the
# vanilla FoodRestoreStamina effect at magnitude 0; C++ listens for the cast and
# maps each spell FormID to an animation event. No Papyrus/VMAD is involved.
$spellDefs = @(
    ,@('OME_Power_MilkSelf', 'OME: Milk Yourself')
)
$spellFirstFormId = $FirstFormId + $items.Count

$out = New-Object System.IO.MemoryStream
$w = New-Object System.IO.BinaryWriter($out)

# HEDR is 12 bytes in SSE: version, numRecords, nextObjectID.
$hedr = New-Object System.IO.MemoryStream
$hw = New-Object System.IO.BinaryWriter($hedr)
$hw.Write([single]1.7)
$hw.Write([uint32]($items.Count + $spellDefs.Count))
$hw.Write([uint32]($spellFirstFormId + $spellDefs.Count))
$hw.Flush()

$tes4Payload = New-Object System.IO.MemoryStream
$tw = New-Object System.IO.BinaryWriter($tes4Payload)
$tw.Write((Sub 'HEDR' ($hedr.ToArray())))
$tw.Write((Sub 'CNAM' (ZString 'OMilkEconomy contributors')))
$tw.Write((Sub 'MAST' (ZString 'Skyrim.esm')))
$tw.Write((Sub 'DATA' ([byte[]](0, 0, 0, 0, 0, 0, 0, 0))))
$tw.Flush()
$tes4 = $tes4Payload.ToArray()

$w.Write([System.Text.Encoding]::ASCII.GetBytes('TES4'))
$w.Write([uint32]$tes4.Length)
$w.Write([uint32]0)   # flags
$w.Write([uint32]0)   # formID
$w.Write([uint32]0)   # timestamp/version control
$w.Write([uint16]44)  # form version (SSE)
$w.Write([uint16]0)
$w.Write($tes4)

$grupPayload = New-Object System.IO.MemoryStream
$gw = New-Object System.IO.BinaryWriter($grupPayload)
$formId = $FirstFormId
foreach ($item in $items) {
    $recPayload = New-Object System.IO.MemoryStream
    $rw = New-Object System.IO.BinaryWriter($recPayload)
    foreach ($s in $tmpl.Subs) {
        switch ($s.Sig) {
            'EDID' { $rw.Write((Sub 'EDID' (ZString $item.Edid))) }
            'FULL' { $rw.Write((Sub 'FULL' (ZString $item.Name))) }
            'KWDA' {
                $kw = New-Object System.IO.MemoryStream
                $kww = New-Object System.IO.BinaryWriter($kw)
                $kww.Write([uint32]$item.Keyword)
                $kww.Flush()
                $rw.Write((Sub 'KWDA' $kw.ToArray()))
            }
            'ENIT' {
                $enit = [byte[]]$s.Data.Clone()
                [BitConverter]::GetBytes([uint32]$item.Value).CopyTo($enit, 0)
                [BitConverter]::GetBytes([uint32]$item.Flags).CopyTo($enit, 4)
                $rw.Write((Sub 'ENIT' $enit))
            }
            'EFID' { }   # replaced by the explicit effect list below
            'EFIT' { }
            default { $rw.Write((Sub $s.Sig $s.Data)) }
        }
    }
    foreach ($fx in $item.Effects) {
        $efid = New-Object System.IO.MemoryStream
        $ew = New-Object System.IO.BinaryWriter($efid)
        $ew.Write([uint32]$fx.Form)
        $ew.Flush()
        $rw.Write((Sub 'EFID' $efid.ToArray()))

        $efit = New-Object System.IO.MemoryStream
        $fw = New-Object System.IO.BinaryWriter($efit)
        $fw.Write([single]$fx.Mag)
        $fw.Write([uint32]0)          # area
        $fw.Write([uint32]$fx.Dur)    # duration (seconds)
        $fw.Flush()
        $rw.Write((Sub 'EFIT' $efit.ToArray()))
    }
    $rw.Flush()
    $rec = $recPayload.ToArray()

    $gw.Write([System.Text.Encoding]::ASCII.GetBytes('ALCH'))
    $gw.Write([uint32]$rec.Length)
    $gw.Write([uint32]0)
    # Own records: high byte = number of masters in THIS plugin (1 = Skyrim.esm).
    # Writing 0x00xxxxxx makes the loader treat them as Skyrim overrides.
    $gw.Write([uint32](0x01000000 -bor $formId))
    $gw.Write([uint32]0)
    $gw.Write([uint16]44)
    $gw.Write([uint16]0)
    $gw.Write($rec)
    $formId++
}
$gw.Flush()
$grup = $grupPayload.ToArray()

$w.Write([System.Text.Encoding]::ASCII.GetBytes('GRUP'))
$w.Write([uint32](24 + $grup.Length))
$w.Write([System.Text.Encoding]::ASCII.GetBytes('ALCH'))
$w.Write([uint32]0)
$w.Write([uint16]0)
$w.Write([uint16]0)
$w.Write([uint32]0)
$w.Write($grup)
$w.Flush()

# --- 4) Animation powers (SPEL, lesser powers) ------------------------------
# Each record is self-delivery and has a zero-magnitude Restore Stamina effect.
# The C++ sink matches the spell FormID and sends the matching Pandora event.
$spellGroupPayload = New-Object System.IO.MemoryStream
$sgw = New-Object System.IO.BinaryWriter($spellGroupPayload)
$spellFormId = $spellFirstFormId
foreach ($def in $spellDefs) {
    $edid = $def[0]
    $name = $def[1]

    $spit = New-Object System.IO.MemoryStream
    $spw = New-Object System.IO.BinaryWriter($spit)
    $spw.Write([single]0.0)        # cost
    $spw.Write([uint32]0x00300001) # flags (same as the vanilla power template)
    $spw.Write([uint32]3)          # type: Lesser Power
    $spw.Write([single]0.0)        # charge time
    $spw.Write([uint32]1)          # cast type: fire and forget
    $spw.Write([uint32]0)          # delivery: self
    $spw.Write([uint32]0)          # actor value
    $spw.Write([uint32]0)
    $spw.Write([uint32]0)
    $spw.Flush()

    $efid = New-Object System.IO.MemoryStream
    $ew = New-Object System.IO.BinaryWriter($efid)
    $ew.Write([uint32]0x000F33CC)  # FoodRestoreStamina (magnitude 0 below)
    $ew.Flush()

    $efit = New-Object System.IO.MemoryStream
    $fw = New-Object System.IO.BinaryWriter($efit)
    $fw.Write([single]0.0)         # magnitude
    $fw.Write([uint32]0)           # area
    $fw.Write([uint32]0)           # duration
    $fw.Flush()

    $recPayload = New-Object System.IO.MemoryStream
    $rw = New-Object System.IO.BinaryWriter($recPayload)
    $rw.Write((Sub 'EDID' (ZString $edid)))
    $rw.Write((Sub 'FULL' (ZString $name)))
    $rw.Write((Sub 'SPIT' $spit.ToArray()))
    $rw.Write((Sub 'EFID' $efid.ToArray()))
    $rw.Write((Sub 'EFIT' $efit.ToArray()))
    $rw.Flush()
    $rec = $recPayload.ToArray()

    $sgw.Write([System.Text.Encoding]::ASCII.GetBytes('SPEL'))
    $sgw.Write([uint32]$rec.Length)
    $sgw.Write([uint32]0)
    $sgw.Write([uint32](0x01000000 -bor $spellFormId))
    $sgw.Write([uint32]0)
    $sgw.Write([uint16]44)
    $sgw.Write([uint16]0)
    $sgw.Write($rec)
    $spellFormId++
}
$sgw.Flush()
$spellGroup = $spellGroupPayload.ToArray()

$w.Write([System.Text.Encoding]::ASCII.GetBytes('GRUP'))
$w.Write([uint32](24 + $spellGroup.Length))
$w.Write([System.Text.Encoding]::ASCII.GetBytes('SPEL'))
$w.Write([uint32]0)
$w.Write([uint16]0)
$w.Write([uint16]0)
$w.Write([uint32]0)
$w.Write($spellGroup)
$w.Flush()

[System.IO.File]::WriteAllBytes($OutEsp, $out.ToArray())
"Wrote $OutEsp ($($out.Length) bytes, $($items.Count) items, $($spellDefs.Count) powers, first FormID 0x$('{0:X4}' -f $FirstFormId))"
