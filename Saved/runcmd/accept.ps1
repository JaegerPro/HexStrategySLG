# accept.ps1 - ONE command, ONE verdict. Windows PowerShell 5.1 -> keep this file ASCII-only.
#
#   accept.ps1          : [1]+[S]              (~30s)   DEFAULT = detection only
#   accept.ps1 -Full    : [1]+[S]+[2]+[3]      (~115s)  opt-in  = detection + pool diagnosis
#   accept.ps1 -Feed    : [1]+[S]+[F]          (~90s)   opt-in  = detection + command feed check
#   accept.ps1 -Full -Feed : everything        (~175s)  after touching the command / replay layer
#   accept.ps1 -Quick   : identical to the default (kept so old habits keep working)
#
#   [F] command feed    : replays a file that contains ALL command kinds and asserts every player
#                         command reached its own handler (see acc_feed.ps1). Needed because the
#                         baseline file used by [1] has zero player commands.
#   [S] also carries the command round-trip self check ([CmdSelfCheck]), which rides inside [1].
#
# The split is deliberate (2026-09-21): DETECTION asks "did anything change?" and needs one
# comparison; DIAGNOSIS asks "why did it change?" and is only needed once something is red.
#   [1] golden          : same build, two runs must be identical        (detection)
#   [S] structure       : tower breaches / unregistered files / pool-residual warnings + TREND
#                         (detection for things that never show up in the fingerprint)
#   [2] pool LIFO/FIFO  : reusing a DIFFERENT actor must not change play (diagnosis)
#   [3] pool ON/OFF     : pooling at all must not change play            (diagnosis, strongest)
# [2]/[3] are NOT less important - they are just not needed on every green run. Run them
# directly (acc_pool.ps1 / acc_pool_cost.ps1) or via -Full when you touched pooled state.
#
# ONE ENTRY POINT ONLY. Do not add a second *accept*/gate script: two entry points means
# neither is trusted, and DONE means "this one is green". New checks get wired in HERE.
#
# Individual reports stay where the sub-scripts write them; this file only summarises.
# NOTE: do NOT name helper functions after PowerShell aliases (Echo/Diff/Where/Copy...) -
# aliases take precedence over functions, so the call silently becomes the alias.
param([switch]$Quick, [switch]$Full, [switch]$Feed)

$root = 'd:\UnrealProjects\DreamProject'
$R    = "$root\Saved\Replay"
$out  = "$R\accept_report.txt"

function L($s) { [string]$s | Out-File -Append -Encoding utf8 $out }
function RunScript([string]$file, [string[]]$extra) {
    $a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $file) + $extra
    Start-Process powershell -ArgumentList $a -Wait -WindowStyle Hidden
}
function EchoMatches([string]$file, [string]$pattern) {
    Get-Content $file -Encoding utf8 -ErrorAction SilentlyContinue |
        Where-Object { $_ -match $pattern } |
        ForEach-Object { L ("      " + $_.Trim()) }
}

"" | Out-File -Encoding utf8 $out
L ("=== accept  " + (Get-Date -Format 'HH:mm:ss') + "   quick=" + $Quick.IsPresent + " ===")
Get-Process UnrealEditor-Cmd -ErrorAction SilentlyContinue | Stop-Process -Force

# ---- [1] golden: same build must reproduce itself -------------------------------------------------
RunScript "$root\Saved\runcmd\verify.ps1" @('-Mode', 'golden')
$g = Get-Content "$R\verify_report.txt" -Encoding utf8 -Raw
if ($g -match '==> IDENTICAL') { $v1 = 'GREEN' } else { $v1 = 'RED' }
L ("[1] golden (same build reproducible) : " + $v1)
EchoMatches "$R\verify_report.txt" 'current hashes|==>'

# ---- [S] structure + hygiene: read-only, ALWAYS runs (even in -Quick) ------------------------------
# These three numbers are the ones that are NOT covered by replaying the game:
#   tower h->h breaches : an interface that knows a higher floor (structural coupling)
#   unmapped files      : a new file that was never placed in the tower  (rule 3, mechanically)
#   pool residual warns : a field that came back from reuse with last life's value
RunScript "$root\Saved\runcmd\dep_survey.ps1" @()
$dtxt = ''
if (Test-Path "$R\dep_survey.txt") { $dtxt = (Get-Content "$R\dep_survey.txt" -Encoding utf8) -join "`n" }

$breachH = -1
$m = [regex]::Match($dtxt, 'of which header->header: (\d+)')
if ($m.Success) { $breachH = [int]$m.Groups[1].Value }
$unmapped = -1
$m = [regex]::Match($dtxt, 'mapped files: \d+ / \d+\s+unmapped: (\d+)')
if ($m.Success) { $unmapped = [int]$m.Groups[1].Value }
$breachT = -1
$m = [regex]::Match($dtxt, 'TOWER BREACHES \(upward includes\): (\d+)')
if ($m.Success) { $breachT = [int]$m.Groups[1].Value }

# pool residual: match the LOG LEVEL prefix, not the word "Warning" - the judge's own info line
# contains the word ("...listed as Warning..."), and matching that produced a false RED once.
$pwarn = @(Select-String -Path "$R\longB_fast.log" -Pattern 'LogVariantStrategy: Warning: \[PoolResidual\]' -ErrorAction SilentlyContinue)
$props = 'n/a'
$m = [regex]::Match(((@(Select-String -Path "$R\longB_fast.log" -Pattern 'PoolResidual' -ErrorAction SilentlyContinue) | ForEach-Object { $_.Line }) -join ' '), 'BP_Army_C_\d+[^0-9]*(\d+)')
if ($m.Success) { $props = $m.Groups[1].Value }

# command round-trip self check: it rides inside the [1] run (see [CmdSelfCheck] in the log).
# It catches "a field was silently dropped" - the failure mode that never shows up as an error.
$cfail = @(Select-String -Path "$R\longB_fast.log" -Pattern '\[CmdSelfCheck\] result=fail' -ErrorAction SilentlyContinue)

# command layer SHAPE check retired on 2026-10-20: there is only ONE command type now (UHexCommandCall),
# so "adding a kind costs one file" and "every kind implements Execute" have nothing left to guard.
# The remaining concern (Record must not depend on gameplay modules) is still covered by the tower check below.

$vS = 'GREEN'
if ($unmapped -ne 0 -or $breachH -lt 0 -or $breachT -lt 0) { $vS = 'RED' }
if ($pwarn.Count -gt 0) { $vS = 'RED' }
if ($cfail.Count -gt 0) { $vS = 'RED' }
L ("[S] tower           h->h breaches=" + $breachH + "   unregistered files=" + $unmapped + "   (total upward=" + $breachT + ") : " + $vS)
L ("[S] pool residual   warnings=" + $pwarn.Count + "   properties compared=" + $props)
L ("[S] cmd selfcheck   failures=" + $cfail.Count + "   (write -> read -> compare every field of the command)")

# ---- trend vs previous accept run: is the framework getting MORE or LESS true? ---------------------
$vals = [ordered]@{}
if ($breachH -ge 0)         { $vals['tower_breach_h2h'] = $breachH }
if ($unmapped -ge 0)        { $vals['tower_unmapped']   = $unmapped }
if ($props -match '^\d+$')  { $vals['props_compared']   = [int]$props }
$prev = @{}
if (Test-Path "$R\accept_last.txt") {
    foreach ($ln in (Get-Content "$R\accept_last.txt" -Encoding utf8)) {
        $kv = $ln -split '='
        if ($kv.Count -eq 2) { $prev[$kv[0]] = $kv[1] }
    }
}
foreach ($k in $vals.Keys) {
    $cur = [string]$vals[$k]
    $old = [string]$prev[$k]
    if (-not $old)         { L ("   trend " + $k + " = " + $cur + "   (first run)") }
    elseif ($old -eq $cur) { L ("   trend " + $k + " = " + $cur + "   (=)") }
    else                   { L ("   trend " + $k + " = " + $cur + "   prev " + $old + "   <-- CHANGED") }
}
($vals.Keys | ForEach-Object { $_ + '=' + [string]$vals[$_] }) | Out-File -Encoding utf8 "$R\accept_last.txt"

# ---- [F] command feed check (opt-in): every player command must reach its own handler -------------
$v2 = 'skipped'
$v3 = 'skipped'
$vF = 'skipped'
if ($Feed) {
    RunScript "$root\Saved\runcmd\acc_feed.ps1" @()
    $f = Get-Content "$R\acc_feed_report.txt" -Encoding utf8 -Raw
    if ($f -match '==> PASS') { $vF = 'GREEN' } else { $vF = 'RED' }
    L ("[F] command feed (all kinds)        : " + $vF)
    EchoMatches "$R\acc_feed_report.txt" 'player commands|handled =|==>'
}

# ---- [2] pool order / [3] pool ON-OFF (opt-in diagnosis) ------------------------------------------
if ($Full) {
    RunScript "$root\Saved\runcmd\acc_pool.ps1" @()
    $p = Get-Content "$R\acc_pool_report.txt" -Encoding utf8 -Raw
    if ($p -match '==> PASS') { $v2 = 'GREEN' } else { $v2 = 'RED' }
    L ("[2] pool order  LIFO vs FIFO        : " + $v2)
    EchoMatches "$R\acc_pool_report.txt" 'LIFO rows|==>'

    RunScript "$root\Saved\runcmd\acc_pool_cost.ps1" @()
    $c = Get-Content "$R\acc_pool_cost_report.txt" -Encoding utf8 -Raw
    if ($c -match 'ON vs OFF : IDENTICAL') { $v3 = 'GREEN' } else { $v3 = 'RED' }
    L ("[3] pool ON vs OFF                  : " + $v3)
    EchoMatches "$R\acc_pool_cost_report.txt" 'ON vs OFF|OFF1 vs OFF2|fingerprint rows'
}

$bad = @()
if ($v1 -ne 'GREEN') { $bad += '[1]' }
if ($vS -ne 'GREEN') { $bad += '[S]' }
if ($v2 -eq 'RED')   { $bad += '[2]' }
if ($v3 -eq 'RED')   { $bad += '[3]' }
if ($vF -eq 'RED')   { $bad += '[F]' }

if ($bad.Count -eq 0) {
    $all = 'ALL GREEN'
    if ($Full) { $all = 'ALL GREEN (full)' }
    if ($Feed) { $all = $all + ' (feed)' }
} else {
    $all = 'SEE ABOVE'
}
if (-not $Full) { L "[2]/[3] pool diagnosis not run (default). Use -Full, or acc_pool.ps1 / acc_pool_cost.ps1 directly." }
if (-not $Feed) { L "[F] command feed check not run (default). Use -Feed: replays a file containing all command kinds." }

L ""
L ("VERDICT: " + $all)
L "--- the rules this run recites (edit that file, not this script) ---"
$rules = "$root\Source\DreamProject\Variant_Strategy\AI_GUIDELINES\rules.txt"
if (Test-Path $rules) { Get-Content $rules -Encoding utf8 | ForEach-Object { L $_ } }
else { L "(rules.txt not found)" }

L ("=== done " + (Get-Date -Format 'HH:mm:ss') + "   " + $all + " ===")
Get-Content $out -Encoding utf8
