# acc_pool.ps1 - ACCEPTANCE TEST for the pool invariant: "reused == freshly spawned".
#
# Why this test: pooling must be semantically invisible. If we can change ONLY which Actor gets
# reused (pool order LIFO -> FIFO) and the 30-turn state fingerprint changes, then some state is
# leaking across reuse (C++ fields, blueprint variables, timers, subscription slots, ...).
#
# ROOT CAUSE FOUND 2026-09-22. Probe on the T8/S1 `mis` detail showed the two runs sent DIFFERENT
# ARMIES to the SAME city (Army#2 vs Army#7): an AI pick among candidates whose ORDER came from
# Registry (a TMap - its iteration order is insertion/removal history). The AI loops use a strict '<',
# so an equal-score tie keeps whichever candidate was scanned first.
#   FIX (same day): the four list queries - GetCitiesOfFaction / GetSoldiersOfFaction / GetAIFactions /
#   GetAllEntities - now sort by coordinate / enum value before returning.
#   RESULT: this test went from 264 differing rows to 2 (first diff moved to T26/S1, `mis` only).
#   SECOND FIX (same day, same class): a mission now remembers the target's LIFE identity
#   (FHexMission::TargetEntityGuid, filled from the existing AHexEntity::Runtime.EntityID) and every
#   reader goes through FHexMission::GetLiveTargetEntity(). A recycled Actor is then "not the target"
#   exactly like a destroyed one - pool release == Destroy, from the consumer's point of view.
#   RESULT after both fixes: PASS (0 differing rows) - "reused == freshly spawned" now holds.
#   (It is NOT the delegate/subscription queue: both pool orders re-subscribe at the same tail.)
#
# PASS = the two runs produce identical fingerprints.
# Report is written to Saved/Replay/acc_pool_report.txt
$root = 'd:\UnrealProjects\DreamProject'
$rep  = "$root\Saved\Replay\acc_pool_report.txt"
$lifo = "$root\Saved\Replay\longB_fast.log"        # run_long_fast.cmd      (Hex.PoolOrder 0, default)
$fifo = "$root\Saved\Replay\longB_fast_fifo.log"   # run_long_fast_fifo.cmd (Hex.PoolOrder 1)

"" | Out-File -Encoding utf8 $rep
function L($s) { [string]$s | Out-File -Append -Encoding utf8 $rep }
function Get-Hashes([string]$log) {
    if (-not (Test-Path $log)) { return @() }
    (Select-String -Path $log -Pattern 'LogVariantStrategy: \[Replay\] (\[[^]]*\] )?T[0-9]+/S[0-9]+ hash=' |
     Select-Object -ExpandProperty Line) -replace '^.*\[Replay\] ', ''
}

L "=== pool invariance acceptance  $(Get-Date -Format 'HH:mm:ss') ==="

Get-Process UnrealEditor-Cmd -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($f in @($lifo, $fifo)) { if (Test-Path $f) { Remove-Item $f -Force } }

L "--- run A: LIFO (default) ---"
$sw = [Diagnostics.Stopwatch]::StartNew()
Start-Process cmd.exe -ArgumentList '/c d:\UnrealProjects\DreamProject\Saved\runcmd\run_long_fast.cmd' -Wait
L ("seconds: " + [math]::Round($sw.Elapsed.TotalSeconds))

L "--- run B: FIFO (Hex.PoolOrder 1) ---"
$sw = [Diagnostics.Stopwatch]::StartNew()
Start-Process cmd.exe -ArgumentList '/c d:\UnrealProjects\DreamProject\Saved\runcmd\run_long_fast_fifo.cmd' -Wait
L ("seconds: " + [math]::Round($sw.Elapsed.TotalSeconds))

$a = @(Get-Hashes $lifo)
$b = @(Get-Hashes $fifo)
L ("LIFO rows: " + $a.Count + "   FIFO rows: " + $b.Count)

# 0 rows must NEVER read as a pass (learned the hard way: a format change produced "0 vs 0 IDENTICAL")
if ($a.Count -eq 0 -or $b.Count -eq 0) {
    L "==> INVALID: hash extraction returned 0 rows - NOT a pass"
} else {
    $d = Compare-Object -SyncWindow 0 $a $b
    if ($null -eq $d -or $d.Count -eq 0) {
        L "==> PASS: pool order has NO effect - 'reused == freshly spawned' holds for this build"
    } else {
        L ("==> FAIL: pool order still changes the outcome: " + $d.Count + " rows differ")
        $d | Select-Object -First 6 | ForEach-Object { L ("   " + $_.SideIndicator + " " + $_.InputObject) }
        L "   (=> = FIFO only, <= = LIFO only; first differing row = first leaked state)"
    }
}
L "=== done $(Get-Date -Format 'HH:mm:ss') ==="
