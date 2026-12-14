# cmp_influence.ps1 - compare two playtest logs, ignoring the new influence-observer output.
# ASCII only on purpose (same reason as playtest.ps1): Chinese literals are written as \uXXXX
# regex escapes because PowerShell 5.1 reads .ps1 as ANSI on a zh-CN box.
param(
    [string]$Old = 'd:\UnrealProjects\DreamProject\Saved\Replay\playtest_preinfl_18627.log',
    [string]$New = 'd:\UnrealProjects\DreamProject\Saved\Replay\playtest_infl_18627.log'
)

# 开始：命令书 / 结束：剩余书 / 剩余书=
$patStart = '\u5f00\u59cb\uff1a\u547d\u4ee4\u4e66'
$patEnd   = '\u7ed3\u675f\uff1a\u5269\u4f59\u4e66'
$patBook  = '\u5269\u4f59\u4e66='
# 威胁图 | 价值图 | 影响力总量 | 战役        (observer's own output lines)
$patMine  = '\u5a01\u80c1\u56fe|\u4ef7\u503c\u56fe|\u5f71\u54cd\u529b\u603b\u91cf|\u6218\u5f79|\u5f71\u54cd\u529b\u573a\u6784\u5efa'
# 耗时  (per-action wall-clock jitter, not behaviour)
$patTime  = '\u8017\u65f6'

# drop the "[2026.10.12-16.00.38:123][  0]" prefix so only content is compared
function Norm($line) { $line -replace '^\[[^\]]*\]\[[^\]]*\]','' }

function Core($p, $pat) {
    @((Select-String -Path $p -Pattern $pat).Line | ForEach-Object { Norm $_ })
}

"old = $Old"
"new = $New"
""

foreach ($pat in @($patStart, $patEnd, $patBook)) {
    $a = Core $Old $pat
    $b = Core $New $pat
    $d = @(Compare-Object $a $b)
    "$pat  ->  old=$($a.Count)  new=$($b.Count)  diff=$($d.Count)"
}

""

# every [EnemyAI] line, minus timing jitter, minus the observer's three header lines.
# (map body lines carry no [EnemyAI] prefix, so they never enter this set.)
function AILines($p, $dropMine) {
    $r = @((Select-String -Path $p -Pattern '\[EnemyAI\]').Line)
    $r = @($r | Where-Object { $_ -notmatch $patTime })
    if ($dropMine) { $r = @($r | Where-Object { $_ -notmatch $patMine }) }
    return @($r | ForEach-Object { Norm $_ })
}

# 两侧都要滤掉观察输出 —— 旧日志也有，只滤一侧会凭空造出差异
$ea = AILines $Old $true
$eb = AILines $New $true
$ed = @(Compare-Object $ea $eb)
"[EnemyAI] lines (timing + observer output excluded)  ->  old=$($ea.Count)  new=$($eb.Count)  diff=$($ed.Count)"
if ($ed.Count -gt 0) {
    $ed | Where-Object { $_.SideIndicator -eq '=>' } | Select-Object -First 8 | Select-Object -ExpandProperty InputObject
    $ed | Where-Object { $_.SideIndicator -eq '<=' } | Select-Object -First 8 | Select-Object -ExpandProperty InputObject
}

""
# whole-log comparison, timing excluded, observer output excluded
$fa = @((Select-String -Path $Old -Pattern '.').Line | Where-Object { $_ -notmatch $patTime } | ForEach-Object { Norm $_ })
$fb = @((Select-String -Path $New -Pattern '.').Line | Where-Object { $_ -notmatch $patTime } | Where-Object { $_ -notmatch $patMine } | ForEach-Object { Norm $_ })
$fd = @(Compare-Object $fa $fb)
"ALL lines (timing + observer output excluded)  ->  old=$($fa.Count)  new=$($fb.Count)  diff=$($fd.Count)"
if ($fd.Count -gt 0) {
    $fd | Group-Object SideIndicator | ForEach-Object { "   $($_.Name) x$($_.Count)" }
    $fd | Where-Object { $_.SideIndicator -eq '=>' } | Select-Object -First 5 | Select-Object -ExpandProperty InputObject
}
