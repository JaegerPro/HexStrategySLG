# dep_survey.ps1 - dependency survey: project include graph (read-only, changes no source)
# Purpose: give data (not file size) for deciding whether a feature deserves its own file:
#          dependency direction + fan-in/fan-out + mutual includes + file size.
# NOTE: labels are ASCII on purpose - PowerShell 5.1 reads BOM-less .ps1 as ANSI, so CJK
#       literals inside a script get mangled. Keep labels ASCII.
$ErrorActionPreference = 'Stop'
$root = 'd:\UnrealProjects\DreamProject\Source\DreamProject'
$out  = 'd:\UnrealProjects\DreamProject\Saved\Replay\dep_survey.txt'

$files = Get-ChildItem -Path $root -Recurse -File | Where-Object { $_.Extension -eq '.h' -or $_.Extension -eq '.cpp' }
$byName = @{}
foreach ($f in $files) { $byName[$f.Name.ToLower()] = $f }

function Get-DirTag([string]$full) {
    $rel = $full.Substring($root.Length).TrimStart('\')
    $parts = $rel -split '\\'
    # path is Variant_Strategy\<Dir>\<file>: skip the module folder level
    if ($parts.Length -ge 3 -and $parts[0] -eq 'Variant_Strategy') { return $parts[1] }
    if ($parts.Length -ge 2) { return $parts[0] }
    return '(root)'
}

$edges  = @{}
$outDeg = @{}
$inDeg  = @{}
foreach ($f in $files) {
    $key = $f.Name.ToLower()
    $inc = New-Object System.Collections.Generic.List[string]
    foreach ($line in [IO.File]::ReadAllLines($f.FullName)) {
        if ($line -match '^\s*#include\s+"([^"]+)"') {
            $h = [IO.Path]::GetFileName($matches[1]).ToLower()
            if ($byName.ContainsKey($h) -and $h -ne $key) { $inc.Add($h) }
        }
    }
    $edges[$key]  = $inc
    $outDeg[$key] = $inc.Count
}
foreach ($k in $edges.Keys) {
    foreach ($t in $edges[$k]) {
        if (-not $inDeg.ContainsKey($t)) { $inDeg[$t] = 0 }
        $inDeg[$t] = $inDeg[$t] + 1
    }
}

$sb = New-Object System.Text.StringBuilder
function W([string]$s) { [void]$sb.AppendLine($s) }

W "===== dependency survey (project include graph) ====="
W ("source files: " + $files.Count)

W ""
W "--- 1) most included project headers (in-degree top 15) ---"
$inDeg.GetEnumerator() | Sort-Object -Property Value -Descending | Select-Object -First 15 | ForEach-Object {
    $f = $byName[$_.Key]
    W ("  {0,4}  {1}  [{2}]" -f $_.Value, $f.Name, (Get-DirTag $f.FullName))
}

W ""
W "--- 2) files including the most project headers (fan-out top 12) ---"
$outDeg.GetEnumerator() | Sort-Object -Property Value -Descending | Select-Object -First 12 | ForEach-Object {
    $f = $byName[$_.Key]
    W ("  {0,4}  {1}  [{2}]" -f $_.Value, $f.Name, (Get-DirTag $f.FullName))
}

$dirs = @('Core','Entity','SubSystem','UI','FunctionLibrary')
$matrix = @{}
foreach ($a in $dirs) { $matrix[$a] = @{}; foreach ($b in $dirs) { $matrix[$a][$b] = 0 } }
foreach ($k in $edges.Keys) {
    $fa = Get-DirTag $byName[$k].FullName
    foreach ($t in $edges[$k]) {
        $fb = Get-DirTag $byName[$t].FullName
        if ($matrix.ContainsKey($fa) -and $matrix[$fa].ContainsKey($fb)) {
            $matrix[$fa][$fb] = $matrix[$fa][$fb] + 1
        }
    }
}

W ""
W "--- 3) dependency direction between folders (row = includer, col = included) ---"
$header = "        "
foreach ($b in $dirs) { $header = $header + ("{0,10}" -f $b) }
W $header
foreach ($a in $dirs) {
    $row = "{0,-8}" -f $a
    foreach ($b in $dirs) { $row = $row + ("{0,10}" -f $matrix[$a][$b]) }
    W $row
}
W "  (a two-way pair means the layers are not separated: fix direction, not file count)"

W ""
W "--- 4) mutually including header pairs (A includes B and B includes A) ---"
$pairs = New-Object System.Collections.Generic.List[string]
$seen  = @{}
foreach ($k in $edges.Keys) {
    if (-not $k.EndsWith('.h')) { continue }
    foreach ($t in $edges[$k]) {
        if (-not $t.EndsWith('.h')) { continue }
        if ($edges.ContainsKey($t) -and ($edges[$t] -contains $k)) {
            $pairKey = (@($k, $t) | Sort-Object) -join ' + '
            if (-not $seen.ContainsKey($pairKey)) { $seen[$pairKey] = $true; $pairs.Add($pairKey) }
        }
    }
}
if ($pairs.Count -eq 0) { W "  (none)" } else { foreach ($p in $pairs) { W ("  " + $p) } }
W ("  mutual pairs: " + $pairs.Count)

W ""
W "--- 5) biggest files by line count (top 12) ---"
$files | ForEach-Object {
    $lc = ([IO.File]::ReadAllLines($_.FullName)).Length
    [pscustomobject]@{ Lines = $lc; Name = $_.Name; Dir = (Get-DirTag $_.FullName) }
} | Sort-Object -Property Lines -Descending | Select-Object -First 12 | ForEach-Object {
    W ("  {0,6}  {1}  [{2}]" -f $_.Lines, $_.Name, $_.Dir)
}

W ""
W "--- 6) edge kinds between folders: h->h = interface coupling | cpp->h = implementation use ---"
W "    pair                          h->h   cpp->h"
foreach ($a in $dirs) {
    foreach ($b in $dirs) {
        if ($a -eq $b) { continue }
        $hh = 0
        $ch = 0
        foreach ($k in $edges.Keys) {
            if ((Get-DirTag $byName[$k].FullName) -ne $a) { continue }
            $kIsH = $k.EndsWith('.h')
            foreach ($t in $edges[$k]) {
                if ((Get-DirTag $byName[$t].FullName) -ne $b) { continue }
                if ($kIsH) { $hh = $hh + 1 } else { $ch = $ch + 1 }
            }
        }
        if ($hh -gt 0 -or $ch -gt 0) {
            W ("    {0,-10} -> {1,-12}  {2,6}  {3,6}" -f $a, $b, $hh, $ch)
        }
    }
}

function HasStructOrEnum([string]$full) {
    $t = [IO.File]::ReadAllText($full)
    return ($t -match 'USTRUCT\(' -or $t -match 'UENUM\(')
}

W ""
W "--- 7) Entity <-> SubSystem header-to-header edges (only these couple interfaces) ---"
$cnt = 0
foreach ($k in ($edges.Keys | Sort-Object)) {
    if (-not $k.EndsWith('.h')) { continue }
    $da = Get-DirTag $byName[$k].FullName
    foreach ($t in ($edges[$k] | Sort-Object)) {
        if (-not $t.EndsWith('.h')) { continue }
        $db = Get-DirTag $byName[$t].FullName
        $isPair = (($da -eq 'Entity' -and $db -eq 'SubSystem') -or ($da -eq 'SubSystem' -and $db -eq 'Entity'))
        if (-not $isPair) { continue }
        $tag = 'class-only (forward decl may suffice)'
        if (HasStructOrEnum $byName[$t].FullName) { $tag = 'defines USTRUCT/UENUM (by-value use possible)' }
        W ("    {0,-11} -> {1,-11} {2}  ->  {3}   [{4}]" -f $da, $db, $byName[$k].Name, $byName[$t].Name, $tag)
        $cnt = $cnt + 1
    }
}
W ("    header-to-header edges Entity<->SubSystem: " + $cnt)

W ""
W "--- 8) transitive include closure per header (distinct project headers reachable) ---"
W "    this is the number that matters for UE rebuild blast radius"
$hNames = @($edges.Keys | Where-Object { $_.EndsWith('.h') } | Sort-Object)
$closure = @{}
foreach ($h in $hNames) {
    $seen  = @{}
    $stack = New-Object System.Collections.Generic.Stack[string]
    foreach ($t in $edges[$h]) {
        if ($t.EndsWith('.h') -and -not $seen.ContainsKey($t)) { $seen[$t] = $true; $stack.Push($t) }
    }
    while ($stack.Count -gt 0) {
        $cur = $stack.Pop()
        if (-not $edges.ContainsKey($cur)) { continue }
        foreach ($t in $edges[$cur]) {
            if (-not $t.EndsWith('.h')) { continue }
            if (-not $seen.ContainsKey($t)) { $seen[$t] = $true; $stack.Push($t) }
        }
    }
    $closure[$h] = $seen.Count
}
$closure.GetEnumerator() | Sort-Object -Property Value -Descending | ForEach-Object {
    W ("  {0,4}  {1}" -f $_.Value, $byName[$_.Key].Name)
}

function Get-RelPath([string]$full) {
    $rel = $full.Substring($root.Length).TrimStart('\')
    if ($rel.StartsWith('Variant_Strategy\')) { $rel = $rel.Substring('Variant_Strategy\'.Length) }
    return $rel
}

W ""
W "--- 9) TOWER CHECK (rule: only include same or lower floor) ---"
$towerFile = 'd:\UnrealProjects\DreamProject\Source\DreamProject\Variant_Strategy\AI_GUIDELINES\tower_layers.txt'
if (-not (Test-Path $towerFile)) {
    W "  (tower_layers.txt not found - skipped)"
} else {
    $explicit = @{}
    $defaults = New-Object System.Collections.Generic.List[object]
    foreach ($line in [IO.File]::ReadAllLines($towerFile)) {
        $t = $line.Trim()
        if ($t.Length -eq 0 -or $t.StartsWith('#')) { continue }
        $parts = $t -split '\s+'
        if ($parts[0].ToUpper() -eq 'DEFAULT' -and $parts.Length -ge 3) {
            $defaults.Add([pscustomobject]@{ Layer = [int]$parts[1]; Prefix = $parts[2] })
        } elseif ($parts.Length -ge 2) {
            $explicit[$parts[1].ToLower()] = [int]$parts[0]
        }
    }
    $layerOf = @{}
    $unmapped = New-Object System.Collections.Generic.List[string]
    foreach ($k in $edges.Keys) {
        if ($explicit.ContainsKey($k)) { $layerOf[$k] = $explicit[$k]; continue }
        $rel = Get-RelPath $byName[$k].FullName
        if (-not $rel.Contains('\')) { $layerOf[$k] = 6; continue }
        $best = -1
        $bestLayer = 0
        foreach ($d in $defaults) {
            if ($rel.StartsWith($d.Prefix + '\') -and $d.Prefix.Length -gt $best) {
                $best = $d.Prefix.Length
                $bestLayer = $d.Layer
            }
        }
        if ($best -ge 0) { $layerOf[$k] = $bestLayer } else { $unmapped.Add($byName[$k].Name) }
    }
    # A breach must be split by kind, exactly like section 6 does for folder pairs.
    # Why: moving an include from a .h into a .cpp is an IMPROVEMENT (the interface stops
    # knowing the upper floor) but it kept the same total here - the metric punished the fix.
    # That happened for real (HexBuilding: TurnSubsystem.h moved to the .cpp -> total +1).
    $up  = New-Object System.Collections.Generic.List[string]
    $upH = New-Object System.Collections.Generic.List[string]   # .h -> .h : interface coupling (structural)
    $upC = New-Object System.Collections.Generic.List[string]   # .cpp -> .h : implementation use (usually fine)
    foreach ($k in ($edges.Keys | Sort-Object)) {
        if (-not $layerOf.ContainsKey($k)) { continue }
        $la = $layerOf[$k]
        $kIsH = $k.EndsWith('.h')
        foreach ($t in ($edges[$k] | Sort-Object)) {
            if (-not $layerOf.ContainsKey($t)) { continue }
            $lb = $layerOf[$t]
            if ($lb -gt $la) {
                $tag = 'c'
                if ($kIsH) { $tag = 'h' }
                $line = ("    [{0}] breach  L{1} -> L{2}   {3}  includes  {4}" -f $tag, $la, $lb, $byName[$k].Name, $byName[$t].Name)
                $up.Add($line)
                if ($kIsH) { $upH.Add($line) } else { $upC.Add($line) }
            }
        }
    }
    W ("  mapped files: " + $layerOf.Count + " / " + $files.Count + "   unmapped: " + $unmapped.Count)
    if ($unmapped.Count -gt 0) { W ("  unmapped: " + (($unmapped | Sort-Object) -join ', ')) }
    W ("  TOWER BREACHES (upward includes): " + $up.Count)
    W ("    of which header->header: " + $upH.Count + "   cpp->header: " + $upC.Count)
    W "    header->header = the interface really knows the upper floor -> the structural ones."
    W "    cpp->header  = implementation borrows a tool -> usually fine."
    W "    (each one must be either fixed, or accepted on purpose by the owner; listed h first)"
    foreach ($u in $upH) { W $u }
    foreach ($u in $upC) { W $u }
}

[IO.File]::WriteAllText($out, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
Get-Content $out -Encoding UTF8
