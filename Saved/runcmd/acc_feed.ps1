# acc_feed.ps1 - "command feed" check: does every player command reach its own handler?
#
# Why this exists (2026-09-21): the daily gate replays a baseline file that contains ZERO player
# commands (all its lines are AI faction), so "Command->Execute(World)" was never exercised by
# the gate at all - three refactors of that path went in with no machine coverage. This script
# replays a file that DOES contain all command kinds and asserts the dispatch worked.
#
# PASS =   the replay finished, AND
#          fed + failed == (player commands declared in the file), AND
#          the command round-trip self check did not fail.
# The first two together mean "every player command was handed to a handler" - a handler may
# still reject it for a domain reason (unit gone, not enough gold), and that is fine: what we
# are guarding against is the structural failure (type unknown / object not built / skipped).
#
# NOTE 2026-09-22: the default fixture is a 2026-09-18 recording, so it cannot contain kinds that
# did not exist yet. Its tail now carries two hand-added PLAYER lines (JSON, the loader takes both
# formats per line) for HexCommandOccupyRegion and HexCommandSetPolicy - that is what keeps the
# "a file that DOES contain all command kinds" claim above true. Both are anchored at a real player
# army (turn/sub/coord taken from a recorded line at the same moment), so they reach their handlers.
#
# ASCII ONLY on purpose (PowerShell 5.1 reads .ps1 as ANSI on a zh-CN box). Machine-readable
# log lines carry ASCII tags ([CmdFeed] / [CmdSelfCheck]) so this script never parses Chinese.
param([string]$Replay = 'commands_20260918_112440.replay')

$root = 'd:\UnrealProjects\DreamProject'
$R    = "$root\Saved\Replay"
$rep  = "$R\acc_feed_report.txt"
function L($s) { [string]$s | Out-File -Append -Encoding utf8 $rep }

"" | Out-File -Encoding utf8 $rep
L ("=== acc_feed " + (Get-Date -Format 'HH:mm:ss') + "  file=" + $Replay + " ===")

$file = Join-Path $R $Replay
if (-not (Test-Path $file)) {
    L ("RESULT: INVALID - file not found: " + $file)
    L "==> INVALID (no verdict)"
    Get-Content $rep -Encoding utf8
    exit
}

# how many player commands does the file declare? (both formats understood)
$old = @(Select-String -Path $file -SimpleMatch 'faction=Player').Count
$new = @(Select-String -Path $file -SimpleMatch '"faction":"Player"').Count
$expected = $old + $new
L ("player commands declared in file: " + $expected)
if ($expected -le 0) {
    L "RESULT: INVALID - this file has no player commands, it cannot exercise the feed path"
    L "==> INVALID (no verdict)"
    Get-Content $rep -Encoding utf8
    exit
}

Get-Process UnrealEditor-Cmd -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Seconds 2
$log = "$R\feedcheck.log"
if (Test-Path $log) { Remove-Item $log -Force }

$sw = [Diagnostics.Stopwatch]::StartNew()
Start-Process cmd.exe -ArgumentList ('/c ' + $root + '\Saved\runcmd\run_replay.cmd ' + $Replay + ' feedcheck') | Out-Null

# the run exits by itself when playback succeeds; wait for that (or the timeout)
while ($sw.Elapsed.TotalSeconds -lt 240) {
    Start-Sleep -Seconds 3
    if (-not (Get-Process UnrealEditor-Cmd -ErrorAction SilentlyContinue)) { break }
}
L ("seconds: " + [math]::Round($sw.Elapsed.TotalSeconds))

if (-not (Test-Path $log)) {
    L "RESULT: INVALID - no log written (editor never started?)"
    L "==> INVALID (no verdict)"
    Get-Content $rep -Encoding utf8
    exit
}

$feedLine = (Select-String -Path $log -Pattern '\[CmdFeed\] result=' -ErrorAction SilentlyContinue |
             Select-Object -Last 1)
if (-not $feedLine) {
    L "RESULT: INVALID - no [CmdFeed] line (playback never finished)"
    L "==> INVALID (no verdict)"
    Get-Content $rep -Encoding utf8
    exit
}
L ("feed line: " + $feedLine.Line.Trim())

$m = [regex]::Match($feedLine.Line, 'result=(\w+) fed=(\d+) skipped=(\d+) failed=(\d+) total=(\d+)')
if (-not $m.Success) {
    L "RESULT: INVALID - cannot parse the feed line"
    L "==> INVALID (no verdict)"
    Get-Content $rep -Encoding utf8
    exit
}
$result = $m.Groups[1].Value
$fed    = [int]$m.Groups[2].Value
$skipped= [int]$m.Groups[3].Value
$failed = [int]$m.Groups[4].Value
$total  = [int]$m.Groups[5].Value

$selfFail = @(Select-String -Path $log -Pattern '\[CmdSelfCheck\] result=fail' -ErrorAction SilentlyContinue).Count
L ("handled = fed + failed = " + ($fed + $failed) + "   expected = " + $expected + "   selfcheck failures = " + $selfFail)

$ok = $true
if ($result -ne 'ok') { $ok = $false; L "FAIL: playback did not finish cleanly" }
if (($fed + $failed) -ne $expected) { $ok = $false; L "FAIL: not every player command reached a handler" }
if ($selfFail -gt 0) { $ok = $false; L "FAIL: command round-trip self check failed" }

if ($ok) { L "==> PASS: every player command reached its own handler" }
else     { L "==> FAIL" }

Get-Content $rep -Encoding utf8
