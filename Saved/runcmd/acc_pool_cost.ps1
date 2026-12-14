# acc_pool_cost.ps1 - measure what the soldier object pool actually costs / changes.
# NOTE: this file must stay ASCII-only. PowerShell 5.1 reads .ps1 without BOM as ANSI,
# so Chinese comments here get mangled into broken quotes and the script fails to parse.
#
#   A) pool ON  (default) long replay   -> wall time
#   B) pool OFF (Hex.PoolEnabled 0) x2  -> wall time + "same build, two runs identical?" check
#   C) ON vs OFF fingerprints           -> first differing row + first differing channel token
#
# CLOSED 2026-09-22: ON vs OFF is IDENTICAL now. The "expected: different Actor lifecycle" note that
# used to sit here was WRONG - it excused a real defect. The chain, short:
#   1) an AI pick among candidates whose ORDER came from Registry (a TMap - insertion/removal history),
#      with a strict '<' so an equal-score tie went to whoever was scanned first
#      -> the four list queries now sort by coordinate / enum value before returning   (230 rows -> 2)
#   2) the mission target was held as a raw pointer + "same-life" GUID only:
#        pool ON : the target died but its Actor is still parked in the pool (GUID unchanged)
#                  -> the read gate still handed it back as a LIVE target;
#        pool OFF: the same target is pending-kill -> weak ref empty -> gate returned nothing.
#      i.e. the two modes answered "is my target still there?" DIFFERENTLY, both looking plausible.
#      Fix: the single read gate (FHexMission::GetLiveTargetEntity) now requires
#      alive AND on-board AND same-life GUID - the same question ValidateMissionTarget already answered.
#   3) the identity gate also took acc_pool.ps1 (pooling ON twice, LIFO vs FIFO) from 2 rows to 0.
#   => this test IS an invariant again: ON vs OFF must be IDENTICAL. A diff here is a DEFECT, not a
#      lifecycle artifact - dig the first differing row (it prints it) before touching any baseline.
# The `mis`-only signature means order, not a leftover field: a leaked reuse value shows up first in
# sup / trp / res / hp. Later rows differ in more channels - the cascade after the first divergence.
# Report: Saved/Replay/acc_pool_cost_report.txt
$root = 'd:\UnrealProjects\DreamProject'
$R    = "$root\Saved\Replay"
$rep  = "$R\acc_pool_cost_report.txt"
$onLog   = "$R\longB_fast.log"
$offLog  = "$R\longB_fast_nopool.log"
$offKeep = "$R\longB_nopool_1.log"

function L($s) { [string]$s | Out-File -Append -Encoding utf8 $rep }

function Get-Hashes([string]$log) {
    if (-not (Test-Path $log)) { return @() }
    (Select-String -Path $log -Pattern 'LogVariantStrategy: \[Replay\] (\[[^]]*\] )?T[0-9]+/S[0-9]+ hash=' |
     Select-Object -ExpandProperty Line) -replace '^.*\[Replay\] ', ''
}

function RunIt([string]$cmd, [string]$tag) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    Start-Process cmd.exe -ArgumentList ('/c ' + $cmd) -Wait
    $sec = [math]::Round($sw.Elapsed.TotalSeconds, 1)
    L ("--- " + $tag + " : " + $sec + " s")
    return $sec
}

"" | Out-File -Encoding utf8 $rep
L ("=== pool cost / impact measurement  " + (Get-Date -Format 'HH:mm:ss') + " ===")

Get-Process UnrealEditor-Cmd -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($f in @($onLog, $offLog, $offKeep)) { if (Test-Path $f) { Remove-Item $f -Force } }

$tOn   = RunIt "$root\Saved\runcmd\run_long_fast.cmd"        "A: pool ON  (default, LIFO)"
$tOff1 = RunIt "$root\Saved\runcmd\run_long_fast_nopool.cmd" "B: pool OFF (1st)"
if (Test-Path $offLog) { Copy-Item $offLog $offKeep -Force; Remove-Item $offLog -Force }
$tOff2 = RunIt "$root\Saved\runcmd\run_long_fast_nopool.cmd" "C: pool OFF (2nd)"

$a = @(Get-Hashes $onLog)
$b = @(Get-Hashes $offKeep)
$c = @(Get-Hashes $offLog)
L ("fingerprint rows: ON=" + $a.Count + "  OFF1=" + $b.Count + "  OFF2=" + $c.Count)

if ($b.Count -gt 0 -and $c.Count -gt 0) {
    $d = Compare-Object -SyncWindow 0 $b $c
    if ($null -eq $d) {
        L "OFF1 vs OFF2 : IDENTICAL   (pool OFF reproducible on the same build)"
    } else {
        L ("OFF1 vs OFF2 : DIFF=" + $d.Count + "   *** pool OFF not reproducible: judge itself is broken ***")
    }
} else {
    L "no fingerprint rows on the OFF side - run may have failed, check the log"
}

if ($a.Count -gt 0 -and $b.Count -gt 0) {
    $d2 = Compare-Object -SyncWindow 0 $a $b
    if ($null -eq $d2) {
        L "ON vs OFF : IDENTICAL   (pool has no effect on the outcome)"
    } else {
        L ("ON vs OFF : DIFF=" + $d2.Count + "   (pool must be invisible: DEFECT - see the first differing row)")
        # Print the first differing rows: a bare count cannot tell WHICH state channel diverged first, and
        # "which channel at which sub-turn" is the only thing that identifies the mechanism
        # (iteration order? leftover field? actor still alive?). Same shape as acc_pool.ps1.
        #   => = pool OFF only, <= = pool ON only
        $d2 | Select-Object -First 6 | ForEach-Object { L ("   " + $_.SideIndicator + " " + $_.InputObject) }

        # Name the first differing CHANNEL TOKEN of the first differing sub-turn (fac / trp / mis / own / ...).
        # Rows are long; the eye cannot reliably tell which token moved.
        $onByTs  = @{}
        $offByTs = @{}
        $tsOrder = New-Object System.Collections.Generic.List[string]
        $tsPattern = '^T[0-9]+/S[0-9]+$'
        foreach ($r in $a) { $k = (($r -split ' ') | Where-Object { $_ -match $tsPattern } | Select-Object -First 1); if ($k) { $onByTs[$k] = $r } }
        foreach ($r in $b) {
            $k = (($r -split ' ') | Where-Object { $_ -match $tsPattern } | Select-Object -First 1)
            if ($k) { $offByTs[$k] = $r; $tsOrder.Add($k) }
        }
        foreach ($k in $tsOrder) {
            if (-not $onByTs.ContainsKey($k)) { continue }
            if ($onByTs[$k] -eq $offByTs[$k]) { continue }
            $tOff = $offByTs[$k] -split ' '
            $tOn  = $onByTs[$k] -split ' '
            for ($i = 0; $i -lt [Math]::Min($tOff.Count, $tOn.Count); $i++) {
                if ($tOff[$i] -ne $tOn[$i]) {
                    L ("   first differing channel at " + $k + " : OFF " + $tOff[$i] + "   vs   ON " + $tOn[$i])
                    break
                }
            }
            break
        }
    }
}

$avgOff = ($tOff1 + $tOff2) / 2
L ("30-turn replay seconds: ON=" + $tOn + "   OFF=" + $tOff1 + " / " + $tOff2 + "   avg delta=" + [math]::Round($avgOff - $tOn, 1))
L ("ratio OFF/ON = " + [math]::Round($avgOff / [Math]::Max($tOn, 0.1), 2))

$spawnEv = (Select-String -Path $onLog -Pattern 'EHexActionType::Spawn' | Measure-Object).Count
L ("Spawn events in this run = " + $spawnEv + "  (each = one Actor create/reuse; a pool hit skips 24 component creations)")
L ("=== done " + (Get-Date -Format 'HH:mm:ss') + " ===")
