# complexity.ps1 - READ-ONLY measurement: function complexity + comment bloat. Never edits code.
#
# Why: AI-written code "looks right", so reviewing style by eye is useless (AGENTS.md sec.6).
# The only lever that works is turning the rule into a MACHINE-CHECKED NUMBER. This is that ruler.
#
# Thresholds (sources):
#   cognitive 15 = SonarQube S3776 (blocker above it)
#   cyclomatic 10 = McCabe
#   lines 40     = AGENTS.md sec.6 says ~30; 40 is the first-pass sieve
#   comment block <= 3 lines = AGENTS.md sec.6 "no essay-style blocks"
#
# ASCII ONLY on purpose: PowerShell 5.1 reads .ps1 as ANSI on a zh-CN box,
# so non-ASCII literals get mangled into parse errors (same rule as playtest.ps1).
#
# Usage:
#   powershell -File ...\complexity.ps1
#   powershell -File ...\complexity.ps1 -Path <dir> -Out <report file>
param(
    [string]$Path  = 'd:\UnrealProjects\DreamProject\Source\DreamProject\Variant_Strategy\SubSystem\EnemyAI',
    [int]$MaxLines = 40,
    [int]$MaxCyc   = 10,
    [int]$MaxCog   = 15,
    [int]$MaxCommentBlock = 3,
    [int]$MaxCommentLine  = 90,
    [string]$Out = ''
)

$banned = '^(if|for|while|switch|catch|else|do)\b'

$functions = New-Object System.Collections.ArrayList
$cmtBlocks = New-Object System.Collections.ArrayList
$cmtLines  = New-Object System.Collections.ArrayList
$report    = New-Object System.Collections.ArrayList

$files = Get-ChildItem -LiteralPath $Path -Recurse -File |
         Where-Object { $_.Extension -in '.h', '.cpp' } | Sort-Object FullName

foreach ($f in $files)
{
    $L = [IO.File]::ReadAllLines($f.FullName, [Text.Encoding]::UTF8)
    $n = $L.Count
    $rel = $f.Name
    $depth = 0
    $i = 0

    while ($i -lt $n)
    {
        $t = $L[$i].Trim()

        # ---- consecutive // block ----
        if ($t.StartsWith('//'))
        {
            $run = 0
            while (($i + $run) -lt $n -and $L[$i + $run].Trim().StartsWith('//')) { $run++ }
            if ($run -gt $MaxCommentBlock)
            {
                [void]$cmtBlocks.Add([PSCustomObject]@{
                    File = $rel; Line = $i + 1; Lines = $run
                    Head = ($L[$i].Trim() -replace '^//\s*', '')
                })
            }
            $i += $run
            continue
        }

        # ---- over-long single comment ----
        if ($t -match '^//' -or ($t -match '//' -and $t -notmatch '^\s*//'))
        {
            if ($t.Length -gt $MaxCommentLine)
            {
                [void]$cmtLines.Add([PSCustomObject]@{ File = $rel; Line = $i + 1; Chars = $t.Length })
            }
        }

        # ---- function definition probe: signature ends with ), next non-blank line starts with { ----
        $isSig = ($depth -le 1) -and
                 $t.Contains('(') -and
                 ($t -match '\)\s*(const)?\s*(override)?\s*(noexcept)?\s*$') -and
                 ($t -notmatch $banned) -and
                 ($t -notmatch ';$') -and
                 ($t -notmatch '\]\s*\(') -and
                 ($t -notmatch '^(//|\*|/\*)')

        if ($isSig -and ($i + 1) -lt $n)
        {
            $j = $i + 1
            while ($j -lt $n -and $L[$j].Trim() -eq '') { $j++ }

            if ($j -lt $n -and $L[$j].Trim().StartsWith('{'))
            {
                $namePart = ($t -split '\(')[0].Trim()
                $name = ($namePart -split '\s+')[-1]
                $bodyRoot = $depth
                $cyc = 1
                $cog = 0
                $k = $j

                while ($k -lt $n)
                {
                    $code = ($L[$k] -replace '//.*$', '').Trim()
                    $depth += ([regex]::Matches($code, '\{')).Count - ([regex]::Matches($code, '\}')).Count

                    $nest = $depth - $bodyRoot - 1
                    if ($nest -lt 0) { $nest = 0 }

                    $brs = [regex]::Matches($code, '\b(if|for|while|case|catch)\b')
                    $cyc += $brs.Count
                    $cyc += ([regex]::Matches($code, '&&|\|\||\?')).Count
                    foreach ($m in $brs) { $cog += 1 + $nest }
                    $cog += ([regex]::Matches($code, '\belse\b')).Count

                    if ($depth -le $bodyRoot) { break }
                    $k++
                }

                [void]$functions.Add([PSCustomObject]@{
                    File = $rel; Line = $i + 1; Func = "$name"; Lines = ($k + 1) - $i; Cyc = $cyc; Cog = $cog
                })

                $i = $k + 1
                continue
            }
        }

        $depth += ([regex]::Matches($t, '\{')).Count - ([regex]::Matches($t, '\}')).Count
        $i++
    }
}

# ---- report ----
$badFn = $functions | Where-Object { $_.Lines -gt $MaxLines -or $_.Cyc -gt $MaxCyc -or $_.Cog -gt $MaxCog }

[void]$report.Add("=== scanned: $Path")
[void]$report.Add("files $($files.Count) / functions found $($functions.Count)")
[void]$report.Add("thresholds: lines>$MaxLines  cyc>$MaxCyc  cog>$MaxCog  cmtBlock>$MaxCommentBlock  cmtLine>$MaxCommentLine")
[void]$report.Add("")
[void]$report.Add("--- A. functions over threshold ($(@($badFn).Count)) ---")
[void]$report.Add(($badFn | Sort-Object Cog -Descending | Format-Table File, Line, Func, Lines, Cyc, Cog -AutoSize | Out-String -Width 160))
[void]$report.Add("--- B. long comment blocks ($(@($cmtBlocks).Count)) ---")
[void]$report.Add(($cmtBlocks | Sort-Object Lines -Descending | Select-Object -First 20 | Format-Table File, Line, Lines, Head -AutoSize | Out-String -Width 160))
[void]$report.Add("--- C. over-long single comments ($(@($cmtLines).Count)) ---")
[void]$report.Add(($cmtLines | Sort-Object Chars -Descending | Select-Object -First 15 | Format-Table File, Line, Chars -AutoSize | Out-String -Width 160))

if ($Out)
{
    [IO.File]::WriteAllLines($Out, $report, (New-Object Text.UTF8Encoding($true)))
    "report written: $Out"
}
else
{
    $report | ForEach-Object { $_ }
}
