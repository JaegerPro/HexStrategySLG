# ai_sweep.ps1 — AI 迭代用的批量对局台（多配置 × 多局 → 一张表）
#
# 用法：
#   .\ai_sweep.ps1                                  # 默认：3 个种子 × 200 回合，只跑 AI（玩家也交给 AI）
#   .\ai_sweep.ps1 -Seeds 18627,1001 -Turns 300
#   .\ai_sweep.ps1 -Tag before -ExtraCmds "Hex.Foo 1"
#
# 每局输出：结束回合 / 是否提前收场 / 领跑者（城数、占比）/ 存活势力数 / 城池易主次数。
# ASCII ONLY：PowerShell 5.1 在 zh-CN 上按 ANSI 读 .ps1，中文要写成 \uXXXX。
#   阵 = \u9635，营 = \u8425，城 = \u57CE
param(
    [string]$Seeds = '18627,1001,4242',
    [int]$Turns = 200,
    [string]$Tag = 'baseline',
    [string]$ExtraCmds = ''
)
# -File 传参时数组会变成一个字符串，这里自己切（也容忍空格分隔）
$SeedList = @($Seeds -split '[,;\s]+' | Where-Object { $_ -match '^\d+$' } | ForEach-Object { [int]$_ })

$exe = 'D:\Program Files\Epic Games\UE_5.7\Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$proj = 'd:\UnrealProjects\DreamProject\DreamProject.uproject'
$outDir = 'd:\UnrealProjects\DreamProject\Saved\Replay'
$snapshot = '=== T(\d+) \u9635\u8425(\d+) .*\u57CE=(\d+)'

# 统一跑法：玩家阵营也交给 AI（否则玩家静止，量的是"半个游戏"）；
# 玩家出局不死尾（继续打，看 AI 之间能不能滚出雪球）；其余全部默认值（= 原始规则）。
$baseCmds = 'Hex.PlayerAI 1,Hex.EndOnPlayerOut 0'

"tag=$Tag  seeds=$($SeedList -join ',')  turns=$Turns"
"seed | end | early | leader | alive | captures"
foreach ($s in $SeedList) {
    $log = Join-Path $outDir "sweep_${Tag}_$s.log"
    $cmds = "$baseCmds" + $(if ($ExtraCmds) { ",$ExtraCmds" } else { '' }) + ",Replay.Auto $s $Turns"
    & $exe $proj -game -nullrhi -unattended -nosplash '-Map=/Game/Variant_Strategy/LVL_Strategy' `
        "-abslog=$log" "-ExecCmds=$cmds" | Out-Null

    $fin = Select-String -Path $log -Pattern '\[Replay\] === .*?=(\d+) ' | Select-Object -Last 1
    $endTurn = if ($fin) { [int]$fin.Matches[0].Groups[1].Value } else { -1 }
    $early = if ($endTurn -ge 0 -and $endTurn -lt $Turns) { 'YES' } else { 'no' }

    $rows = Select-String -Path $log -Pattern $snapshot |
        ForEach-Object { [pscustomobject]@{ T=[int]$_.Matches[0].Groups[1].Value; F=[int]$_.Matches[0].Groups[2].Value; C=[int]$_.Matches[0].Groups[3].Value } }
    $maxT = ($rows | Measure-Object -Property T -Maximum).Maximum
    $last = @($rows | Where-Object { $_.T -eq $maxT })
    $alive = @($last | Where-Object { $_.C -gt 0 })
    $total = ($last | Measure-Object -Property C -Sum).Sum
    $top = $last | Sort-Object C -Descending | Select-Object -First 1
    $pct = if ($total -gt 0) { [math]::Round(100.0 * $top.C / $total) } else { 0 }
    $captures = (@(Select-String -Path $log -SimpleMatch 'CaptureCity: ')).Count

    "$s | $endTurn | $early | F$($top.F)=$($top.C)/$total ($pct%) | $($alive.Count) | $captures"
}
