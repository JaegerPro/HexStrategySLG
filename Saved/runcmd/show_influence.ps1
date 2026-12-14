# show_influence.ps1 - print the influence-field observer output from a playtest log.
# ASCII only on purpose (same reason as playtest.ps1): Chinese literals are written as \uXXXX
# regex escapes because PowerShell 5.1 reads .ps1 as ANSI on a zh-CN box.
param(
    [string]$Log = 'd:\UnrealProjects\DreamProject\Saved\Replay\playtest_infl_18627.log',
    [int]$SkipDumps = 0        # 0 = first dump
)

$patTot    = '\u5f71\u54cd\u529b\u603b\u91cf'   # 影响力总量
$patThreat = '\u5a01\u80c1\u56fe'               # 威胁图
$patValue  = '\u4ef7\u503c\u56fe'               # 价值图

if (-not (Test-Path $Log)) { "missing log: $Log"; exit 1 }
$lines = [IO.File]::ReadAllLines($Log)

# ---- totals (all dumps) ----
$dumps = 0
for ($k = 0; $k -lt $lines.Count; $k++) {
    if ($lines[$k] -match $patTot) {
        $dumps++
        if ($dumps -gt $SkipDumps) {
            "TOTALS #${dumps}: " + ($lines[$k] -replace '^.*LogEnemyAI:','')
        }
    }
}

function PrintBlock($pat, $want) {
    $seen = 0
    for ($k = 0; $k -lt $lines.Count; $k++) {
        if ($lines[$k] -match $pat) {
            $seen++
            if ($seen -ne $want) { continue }
            ($lines[$k] -replace '^.*LogEnemyAI:','')
            # map body: exactly 61 rows (Dim = 2*Radius+1 = 61); stop early if a new [EnemyAI] line shows up
            for ($j = 1; $j -le 61; $j++) {
                $ln = $lines[$k + $j]
                if ($null -eq $ln) { break }
                if ($ln -match '\[EnemyAI\]') { break }
                $ln
            }
            return
        }
    }
}

""
PrintBlock $patThreat ($SkipDumps + 1)
""
PrintBlock $patValue ($SkipDumps + 1)
