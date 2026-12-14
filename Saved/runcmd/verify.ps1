# verify.ps1 - one-stop verification console (ASCII ONLY on purpose:
#   PowerShell 5.1 reads .ps1 as ANSI on a zh-CN machine, so any Chinese literal
#   can swallow quotes/parens and break parsing. Keep this file pure ASCII.)
#
# Usage (report written to Saved/Replay/verify_report.txt):
#   -Mode golden     one fast run + compare with golden     (~60s)  <- daily use
#   -Mode savegolden save current fast-run hashes as golden  (~60s)
#   -Mode ab          fast + animated runs, compare both     (~4min)
# NOTE 2026-09-28: the '-Mode bp' blueprint compile scan and bpscan.py were removed
#   (user no longer writes blueprints; blueprints are demo-only art). The acceptance
#   gate never consumed it, so nothing else changes.

param(
    [ValidateSet('golden', 'savegolden', 'ab')]
    [string]$Mode = 'golden'
)

$root   = 'd:\UnrealProjects\DreamProject'
$rep    = "$root\Saved\Replay\verify_report.txt"
$fast   = "$root\Saved\Replay\longB_fast.log"
$normal = "$root\Saved\Replay\longA_normal.log"
$golden = "$root\Saved\Replay\golden_hashes.txt"
$editor = 'D:\Program Files\Epic Games\UE_5.7\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'

"" | Out-File -Encoding utf8 $rep
function L($s) { [string]$s | Out-File -Append -Encoding utf8 $rep }
function Kill-UE { Get-Process UnrealEditor-Cmd -ErrorAction SilentlyContinue | Stop-Process -Force; Start-Sleep -Seconds 2 }

# GUARD: a stale binary must NEVER produce a verdict. Happened twice for real:
#   - once by hand: edited code, build failed, ran golden anyway -> "IDENTICAL" from the OLD dll;
#   - once by an external agent: reported "lint clean, please build to verify", build actually failed,
#     the report still printed IDENTICAL.
# A verdict is only meaningful if the binary is newer than every source file.
function Test-FreshBinary {
    $binDir = "$root\Binaries\Win64"
    if (-not (Test-Path $binDir)) { L "STALE-BINARY GUARD: no Binaries/Win64 -> NOT a pass"; return $false }
    $bin = Get-ChildItem $binDir -File | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    $src = Get-ChildItem "$root\Source" -Recurse -File -Include *.h,*.cpp -ErrorAction SilentlyContinue |
           Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $bin -or -not $src) { L "STALE-BINARY GUARD: cannot determine times -> NOT a pass"; return $false }
    L ("binary: " + $bin.Name + "  " + $bin.LastWriteTime + "   newest source: " + $src.Name + "  " + $src.LastWriteTime)
    if ($src.LastWriteTime -gt $bin.LastWriteTime) {
        L "STALE-BINARY GUARD: source is NEWER than the binary (build failed or was skipped) -> NOT a pass"
        return $false
    }
    return $true
}

function Get-Hashes([string]$log) {
    if (-not (Test-Path $log)) { return @() }
    return (Select-String -Path $log -Pattern 'LogVariantStrategy: \[Replay\] (\[[^]]*\] )?T[0-9]+/S[0-9]+ hash=' |
            Select-Object -ExpandProperty Line) -replace '^.*\[Replay\] ', ''
}

function Run-Fast {
    L "--- fast run (30 turns) ---"
    Kill-UE
    if (Test-Path $fast) { Remove-Item $fast -Force }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    Start-Process cmd.exe -ArgumentList '/c d:\UnrealProjects\DreamProject\Saved\runcmd\run_long_fast.cmd' -Wait
    L ("seconds: " + [math]::Round($sw.Elapsed.TotalSeconds))
}

function Run-Normal {
    L "--- animated run (30 turns) ---"
    Kill-UE
    if (Test-Path $normal) { Remove-Item $normal -Force }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    Start-Process cmd.exe -ArgumentList '/c d:\UnrealProjects\DreamProject\Saved\runcmd\run_long_normal.cmd' -Wait
    L ("seconds: " + [math]::Round($sw.Elapsed.TotalSeconds))
}

L "=== verify.ps1 -Mode $Mode   $(Get-Date -Format 'HH:mm:ss') ==="

switch ($Mode) {
    'savegolden' {
        if (-not (Test-FreshBinary)) { L "==> INVALID: refusing to save golden from a stale binary"; break }
        Run-Fast
        $h = Get-Hashes $fast
        $h | Out-File -Encoding utf8 $golden
        L ("golden saved: " + $h.Count + " lines")
    }

    'golden' {
        if (-not (Test-FreshBinary)) { L "==> INVALID: refusing to compare against a stale binary"; break }
        Run-Fast
        $h = Get-Hashes $fast
        if (-not (Test-Path $golden)) { L "no golden yet - run -Mode savegolden first"; break }
        $g = @(Get-Content $golden -Encoding utf8)
        L ("current hashes: " + $h.Count + "   golden hashes: " + $g.Count)
        # GUARD: 0 extracted lines must NEVER read as a pass. Happened once for real:
        # the fingerprint line format changed so the 'hash=' regex matched nothing and the
        # report printed "0 vs 0 ==> IDENTICAL" (a false green - worse than a red).
        if ($h.Count -eq 0 -or $g.Count -eq 0) {
            L "==> INVALID: extraction returned 0 lines (fingerprint format changed?) - NOT a pass"
            break
        }
        $d = Compare-Object -SyncWindow 0 $g $h
        if ($null -eq $d -or $d.Count -eq 0) {
            L "==> IDENTICAL (0 diff): behaviour unchanged"
        } else {
            L ("==> DIFF: " + $d.Count + " (first 6)")
            $d | Select-Object -First 6 | ForEach-Object { L ("   " + $_.SideIndicator + " " + $_.InputObject) }
        }
    }

    'ab' {
        if (-not (Test-FreshBinary)) { L "==> INVALID: refusing to compare with a stale binary"; break }
        Run-Fast
        Run-Normal
        $a = Get-Hashes $normal
        $b = Get-Hashes $fast
        L ("A(animated): " + $a.Count + "   B(fast): " + $b.Count)
        # GUARD: same false-green protection as the golden branch.
        if ($a.Count -eq 0 -or $b.Count -eq 0) {
            L "==> INVALID: extraction returned 0 lines (fingerprint format changed?) - NOT a pass"
            break
        }
        $d = Compare-Object -SyncWindow 0 $a $b
        if ($null -eq $d -or $d.Count -eq 0) { L "==> IDENTICAL (both modes agree)" }
        else { L ("==> DIFF: " + $d.Count); $d | Select-Object -First 6 | ForEach-Object { L ("   " + $_.SideIndicator + " " + $_.InputObject) } }
    }
}

L "=== done $(Get-Date -Format 'HH:mm:ss') ==="
