# playtest.ps1 - "see the effect yourself": run ONE unattended game and print the evidence.
#
# Why this exists: agents used to hand the user a build and ask "can you run it and see?".
# One command here answers "what changed in play?" with numbers instead.
# Companion doc: Source/DreamProject/Variant_Strategy/AI_GUIDELINES/PLAYTEST.md
#
# Usage (ASCII ONLY on purpose: PowerShell 5.1 reads .ps1 as ANSI on a zh-CN box,
#        so Chinese literals are written as \uXXXX inside single-quoted regex patterns):
#   powershell -File d:\UnrealProjects\DreamProject\Saved\runcmd\playtest.ps1
#   powershell -File ...\playtest.ps1 -Seed 1001 -Turns 320 -Tag after -ExtraCmds "Hex.AI.TargetWeight 300"
#
# Prints: end turn / game-end / leader+factions / captures / AI failure profile /
#         entity peak / seconds / the replay file this run recorded / how to watch it.
param(
    [int]$Seed = 18627,
    [int]$Turns = 200,
    [string]$Tag = 'playtest',
    [string]$ExtraCmds = ''
)

$exe  = 'D:\Program Files\Epic Games\UE_5.7\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$proj = 'd:\UnrealProjects\DreamProject\DreamProject.uproject'
$dir  = 'd:\UnrealProjects\DreamProject\Saved\Replay'
$log  = Join-Path $dir ("playtest_${Tag}_$Seed.log")
if (Test-Path $log) { Remove-Item $log -Force }

# PlayerAI 1 = the player faction is driven by AI too (otherwise that faction just sits still and
#              you are measuring half a game). EndOnPlayerOut 0 = a wiped-out player does not end it.
$cmds = 'Hex.PlayerAI 1,Hex.EndOnPlayerOut 0'
if ($ExtraCmds) { $cmds = $cmds + ',' + $ExtraCmds }
$cmds = $cmds + ",Replay.Auto $Seed $Turns"

$before = @(Get-ChildItem "$dir\commands_*.replay" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name)

"=== playtest  tag=$Tag  seed=$Seed  turns=$Turns" + $(if ($ExtraCmds) { "  extra=[$ExtraCmds]" } else { '' })
$sw = [Diagnostics.Stopwatch]::StartNew()
& $exe $proj -game -nullrhi -unattended -nosplash '-Map=/Game/Variant_Strategy/LVL_Strategy' `
    "-abslog=$log" "-ExecCmds=$cmds" | Out-Null
$secs = [math]::Round($sw.Elapsed.TotalSeconds, 1)

if (-not (Test-Path $log)) { "NO LOG WRITTEN - did the run start?  $log"; exit 1 }
$lines = [IO.File]::ReadAllLines($log)

# ---------- turns & ending ----------
$maxT = 0; $endLine = ''; $endTurn = -1; $early = 'no'
foreach ($l in $lines) {
    # turn markers show up as "=== T<n> ..." (AI plan lines carry one every turn, Replay lines too)
    if ($l -match '=== T(\d+)') { $t = [int]$Matches[1]; if ($t -gt $maxT) { $maxT = $t } }
    if ($l -match '\u5bf9\u5c40\u7ed3\u675f') {
        $endLine = ($l -replace '^.*?(Log[A-Za-z]+: )', '$1')
        if ($l -match '\u5bf9\u5c40\] T(\d+)') { $endTurn = [int]$Matches[1] }
    }
}
if ($endLine) { $maxT = [Math]::Max($maxT, $endTurn) }
if ($endLine -and $maxT -lt $Turns) { $early = 'YES' }

# ---------- last known city count per faction ----------
$city = @{}
foreach ($l in $lines) {
    if ($l -match '\u9635\u8425(\d+) .*\u57CE=(\d+)') { $city[[int]$Matches[1]] = [int]$Matches[2] }
}
$total = 0; $city.GetEnumerator() | ForEach-Object { $total += $_.Value }
$alive = @($city.GetEnumerator() | Where-Object { $_.Value -gt 0 }).Count
$topF = 0; $topC = 0
$city.GetEnumerator() | ForEach-Object { if ($_.Value -gt $topC) { $topC = $_.Value; $topF = $_.Key } }
$pct = if ($total -gt 0) { [math]::Round(100.0 * $topC / $total) } else { 0 }

# ---------- activity & failure profile ----------
$caps   = @($lines | Where-Object { $_ -match 'CaptureCity: \u6613\u4e3b' }).Count
$famine = @($lines | Where-Object { $_ -match '\u65ad\u7cae\u9965\u8352' }).Count
$pathF  = @($lines | Where-Object { $_ -match '\u53d6\u6267\u884c\u4f4d\u7f6e\u5931\u8d25' }).Count
$noPath = @($lines | Where-Object { $_ -match 'FindPath \u4e0d\u53ef\u8fbe|\u65e0\u4efb\u4f55\u901a\u8def' }).Count
$recr   = @($lines | Where-Object { $_ -match '\u5f81\u5175\u88ab\u62d2' }).Count
$warn   = @($lines | Where-Object { $_ -match 'Warning' }).Count

# ---------- entity peak ----------
$ents = @($lines | Where-Object { $_ -match 'hash=[0-9A-F]+ \u5b9e\u4f53=(\d+)' } | ForEach-Object { [int]$Matches[1] })
$peak = if ($ents.Count -gt 0) { ($ents | Measure-Object -Maximum).Maximum } else { -1 }

# ---------- the replay this run recorded ----------
$after = @(Get-ChildItem "$dir\commands_*.replay" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name)
$new = @($after | Where-Object { $before -notcontains $_ })

"--- result ---"
"end T$maxT (cap $Turns)   early-end=$early   seconds=$secs"
if ($endLine) { "game end: $endLine" } else { "game end: none (still fighting at T$maxT)" }
"leader: F$topF = $topC/$total ($pct%)    factions alive: $alive"
"captures=$caps    entity peak=$peak    warnings=$warn"
"AI failure profile: famine=$famine  path-fail=$pathF  no-path=$noPath  recruit-denied=$recr"
if ($new.Count -gt 0) {
    "recorded replay: d:/UnrealProjects/DreamProject/Saved/Replay/" + $new[0]
    "to watch it (console, from a fresh turn-0 session):"
    "    Hex.EndOnPlayerOut 0"
    "    HexReplay.Play d:/UnrealProjects/DreamProject/Saved/Replay/" + $new[0] + " -1 0 0.1 1 30"
} else {
    "recorded replay: (none new - recording may be off)"
}
