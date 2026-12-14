# comments.ps1 - the comment standard as a three-stage tool: 建立契约 -> 扫描 -> 修改.
#   stage 1  the contract lives in ONE text file next to this script (comments.rule.txt). Missing =
#            created once with the standard's numbers; from then on you edit that file, not the script.
#   stage 2  scan: every rule becomes a number + a file:line list (see the report sections below).
#   stage 3  -Fix prints the plan (dry run). -Apply writes it: MOVE record-blocks to
#            AI_GUIDELINES/contracts/history/<module>.history.md, DEL empty // lines, WRAP >90-char lines.
#            Nothing else is ever touched automatically - the rest is judgement, and is only listed.
#
# Why a second ruler exists: complexity.ps1 only measures comments OUTSIDE function bodies
#   (its body scanner jumps ahead with "$i = $k + 1"), so the worst essays -- the ones sitting
#   inside the functions you actually review -- were never counted. This one counts comments
#   EVERYWHERE and turns the standard into numbers you can fail:
#     1) keep only two kinds: (a) ONE line = what it does + non-obvious params;
#        (b) a rule that would cause a wrong edit, prefixed with the star-contract marker.
#     2) never keep: restating the code / "what I was thinking" / measured numbers /
#        "tried X then reverted" -> those belong in contracts/<module>.history.md.
#
# Budgets (defaults; every one is a -param so you can tighten/loosen):
#   banner (leading block of a file) <= 5 lines | any other // block <= 3 lines | single line <= 90 chars
#   comments inside one function <= 25% of its lines | per file: .h <= 20%, .cpp <= 12%
#
# A comment line carrying the star-contract marker is exempt from the block/prose checks (it is
#   the ONE kind of prose the standard keeps). Marker spelled here as \u2605\u5951\u7ea6.
#
# ASCII ONLY on purpose: PowerShell 5.1 reads .ps1 as ANSI on a zh-CN box, so non-ASCII literals
# get mangled into parse errors. Chinese patterns are written as \uXXXX inside single-quoted
# regexes (same trick playtest.ps1 documents; .NET regex understands \uXXXX).
#
# Usage:
#   powershell -NoProfile -File ...\comments.ps1
#   powershell -NoProfile -File ...\comments.ps1 -Path <dir> -Out <report file> -MaxFnPct 15
param(
    [string]$Path = 'd:\UnrealProjects\DreamProject\Source\DreamProject\Variant_Strategy',
    [int]$MaxBanner = 5,
    [int]$MaxBlock = 3,
    [int]$MaxLine = 90,
    [int]$MaxFnPct = 25,
    [int]$MaxHeaderPct = 35,
    [int]$MaxCppPct = 20,
    [int]$MinLines = 50,
    [int]$MaxVarCmt = 1,
    [string]$Rule = '',
    [switch]$Fix,
    [switch]$Apply,
    [switch]$MoveHistory,
    [string]$Out = ''
)

# ---- stage 1: the contract. All rules live in ONE text file; the script only reads it.
#      Missing contract = created once (with the standard's numbers), then you edit it.
if (-not $Rule) { $Rule = Join-Path $PSScriptRoot 'comments.rule.txt' }
if (-not (Test-Path -LiteralPath $Rule))
{
    $default = @(
        '# comments.rule - the contract comments.ps1 enforces. key = value, # starts a comment.',
        '# Edit the numbers here, not the script. Tighten one step after each cleanup round.',
        'maxBannerLines = 5',
        'maxBlockLines  = 3',
        'maxLineChars   = 90',
        'maxFnCmtPct    = 25',
        'maxHeaderPct   = 35',
        'maxCppPct      = 20',
        'minFileLines   = 50',
        '# UHT copies the comment above UPROPERTY into the hover tooltip: 1 line = 1 line of hover text.',
        'maxVarCmtLines = 1',
        'check.MEASURED = on',
        'check.STORY    = on',
        'check.WHY      = on',
        'moveHistory    = on'
    )
    [IO.File]::WriteAllLines($Rule, $default, (New-Object Text.ASCIIEncoding))
    "contract created - edit it, then re-run: $Rule"
    return
}
$chkMeasured = $true; $chkStory = $true; $chkWhy = $true; $ruleMoves = $false
foreach ($rln in [IO.File]::ReadAllLines($Rule, [Text.Encoding]::UTF8))
{
    $s = $rln.Trim()
    if ($s -eq '' -or $s.StartsWith('#')) { continue }
    $kv = $s -split '=', 2
    if ($kv.Count -lt 2) { continue }
    $k = $kv[0].Trim(); $v = ($kv[1] -replace '#.*$', '').Trim()
    switch ($k)
    {
        'maxBannerLines' { $MaxBanner    = [int]$v }
        'maxBlockLines'  { $MaxBlock     = [int]$v }
        'maxLineChars'   { $MaxLine      = [int]$v }
        'maxFnCmtPct'    { $MaxFnPct     = [int]$v }
        'maxHeaderPct'   { $MaxHeaderPct = [int]$v }
        'maxCppPct'      { $MaxCppPct    = [int]$v }
        'minFileLines'   { $MinLines     = [int]$v }
        'maxVarCmtLines' { $MaxVarCmt    = [int]$v }
        'check.MEASURED' { $chkMeasured  = ($v -eq 'on') }
        'check.STORY'    { $chkStory     = ($v -eq 'on') }
        'check.WHY'      { $chkWhy       = ($v -eq 'on') }
        'moveHistory'    { $ruleMoves    = ($v -eq 'on') }
    }
}
$doMove = $ruleMoves -or [bool]$MoveHistory
$histDir = Join-Path $Path 'AI_GUIDELINES\contracts\history'
if (-not (Test-Path -LiteralPath (Join-Path $Path 'AI_GUIDELINES')))
{
    # -Path is a sub-folder, not the module root: there is no history folder to move records into.
    $doMove = $false
    $noMoveWhy = 'no AI_GUIDELINES under -Path -> MOVE disabled (point -Path at the Variant_Strategy root)'
}
$ops = @{}
$opCount = 0
function Add-Op([string]$p, $op)
{
    if (-not $ops.ContainsKey($p)) { $ops[$p] = New-Object System.Collections.ArrayList }
    [void]$ops[$p].Add($op)
    $script:opCount++
}
$ruleWord = '\u4e0d\u8bb8|\u5fc5\u987b|\u4e0d\u8981|\u7981\u6b62|\u7edd\u4e0d\u80fd|\u53ea\u80fd'

# ---- the prose patterns: things the standard says must not stay in code ----
# kind: MEASURED = measured numbers / experiment log ; STORY = "what I was thinking" / history
$prose = [ordered]@{
    'MEASURED' = '\u5b9e\u6d4b|\bT\d+\b|\d+%|\u00d7\d+|\bseed\b'
    'STORY'    = '\u539f\u6765|\u539f\u672c|\u65e7\u7248|\u66fe\u7ecf|\u5f53\u65f6|\u8bd5\u8fc7|\u9000\u56de'
    'WHY'      = '\u4e3a\u4ec0\u4e48|\u4e3a\u4f55|\u76ee\u7684\u662f|\u80cc\u666f|\u7ed3\u8bba'
}
$mark = '\u2605\u5951\u7ea6'   # star-contract marker: exempt

# identifiers that are code grammar, not "the comment repeats the code"
$stop = @('const', 'return', 'static', 'public', 'private', 'protected', 'virtual', 'override',
          'struct', 'class', 'namespace', 'include', 'nullptr', 'false', 'true', 'TEXT', 'UE_LOG',
          'else', 'while', 'switch', 'break', 'continue', 'int32', 'float', 'double', 'bool')

$banned = '^(if|for|while|switch|catch|else|do)\b'
$files = Get-ChildItem -LiteralPath $Path -Recurse -File |
         Where-Object { $_.Extension -in '.h', '.cpp' } | Sort-Object FullName

$fns      = New-Object System.Collections.ArrayList   # function-level: comments inside the body
$blocks   = New-Object System.Collections.ArrayList   # // blocks > MaxBlock (banner excluded)
$banners  = New-Object System.Collections.ArrayList   # leading blocks > MaxBanner
$longs    = New-Object System.Collections.ArrayList
$proseHit = New-Object System.Collections.ArrayList
$varCmt   = New-Object System.Collections.ArrayList
$repeat   = New-Object System.Collections.ArrayList
$fileRows = New-Object System.Collections.ArrayList
$allCmt = 0; $allCode = 0; $allCmtH = 0; $allCodeH = 0; $allCmtC = 0; $allCodeC = 0

foreach ($f in $files)
{
    $L = [IO.File]::ReadAllLines($f.FullName, [Text.Encoding]::UTF8)
    $n = $L.Count
    $rel = $f.Name
    $relPath = $f.FullName.Substring($Path.Length).TrimStart('\')
    $i = 0; $depth = 0; $bannerLen = 0

    # ---- per-file totals: every non-blank line counts once, as a full-line comment or as code.
    #      (The structural scan below jumps over function bodies, so it must NOT own these totals.)
    $cmt = 0; $code = 0
    foreach ($ln in $L)
    {
        $tx = $ln.Trim()
        if ($tx -eq '') { continue }
        if ($tx.StartsWith('//')) { $cmt++ } else { $code++ }
    }

    # ---- leading block ----
    while ($i -lt $n -and $L[$i].Trim().StartsWith('//')) { $bannerLen++; $i++ }
    if ($bannerLen -gt $MaxBanner)
    {
        [void]$banners.Add([PSCustomObject]@{ File = $rel; Lines = $bannerLen
            Head = ($L[0].Trim() -replace '^//\s*', '') })
    }

    while ($i -lt $n)
    {
        $t = $L[$i].Trim()

        # ---- a // block (banner already consumed above) ----
        if ($t.StartsWith('//'))
        {
            $run = 0
            while (($i + $run) -lt $n -and $L[$i + $run].Trim().StartsWith('//')) { $run++ }
            $exempt = $false
            for ($x = 0; $x -lt $run; $x++) { if ($L[$i + $x] -match $mark) { $exempt = $true } }

            if ($run -gt $MaxBlock -and -not $exempt)
            {
                [void]$blocks.Add([PSCustomObject]@{ File = $rel; Line = $i + 1; Lines = $run
                    Head = ($L[$i].Trim() -replace '^//\s*', '') })
            }

            # ---- variable tooltips: UHT copies the comment above UPROPERTY into the hover text,
            #      so >1 line here = a wall of text when the mouse rests on the variable.
            # the comment must sit IMMEDIATELY above the macro: UHT ignores it if a blank line separates them
            $k2 = $i + $run
            if ($k2 -lt $n -and $L[$k2] -match 'UPROPERTY\s*\(' -and $run -gt $MaxVarCmt)
            {
                [void]$varCmt.Add([PSCustomObject]@{ File = $rel; Line = $i + 1; Lines = $run
                    Head = ($L[$i].Trim() -replace '^//\s*', '') })
            }

            # ---- stage 3 plan (only with -Fix; written only with -Apply). Line by line on purpose:
            #      a block usually MIXES one useful line with two lines of record - moving the whole
            #      block would throw the useful line away. Guards per line: no star-contract marker,
            #      no imperative wording (that is a rule -> report only, never auto-moved).
            if ($Fix -and -not $exempt)
            {
                $rec = @(); $inMove = @{}
                for ($x = 0; $x -lt $run; $x++)
                {
                    $c2 = $L[$i + $x].Trim()
                    $rec += ((($chkMeasured -and $c2 -match $prose['MEASURED']) -or
                              ($chkStory    -and $c2 -match $prose['STORY'])) -and
                             -not ($c2 -match $ruleWord))
                }
                # a record is moved only as a whole self-contained stretch (never half a sentence)
                $s = -1
                for ($x = 0; $x -le $run; $x++)
                {
                    if ($x -lt $run -and $doMove -and $rec[$x]) { if ($s -lt 0) { $s = $x }; continue }
                    if ($s -ge 0)
                    {
                        $e = $x - 1
                        $headOk = ($s -eq 0) -or ($L[$i + $s - 1].Trim() -match '[\u3002\uff1b\uff01\uff1f.]$')
                        $tailOk = ($e -eq $run - 1) -or ($L[$i + $e].Trim() -match '[\u3002\uff1b\uff01\uff1f.]$')
                        if ($headOk -and $tailOk)
                        {
                            Add-Op $f.FullName (@{ Kind = 'MOVE'; Index = $i + $s; Run = $e - $s + 1
                                Lines = @($L[($i + $s)..($i + $e)]) })
                            for ($y = $s; $y -le $e; $y++) { $inMove[$y] = $true }
                        }
                        $s = -1
                    }
                }
                for ($x = 0; $x -lt $run; $x++)
                {
                    if ($inMove[$x]) { continue }
                    $c2 = $L[$i + $x].Trim()
                    if ($c2 -match '^//\s*$') { Add-Op $f.FullName (@{ Kind = 'DEL'; Index = $i + $x }) }
                    elseif ($c2.Length -gt $MaxLine -and $run -lt $MaxBlock)
                    { Add-Op $f.FullName (@{ Kind = 'WRAP'; Index = $i + $x; Raw = $L[$i + $x] }) }
                }
            }

            for ($x = 0; $x -lt $run; $x++)
            {
                $c = $L[$i + $x].Trim()
                if ($c.Length -gt $MaxLine) { [void]$longs.Add([PSCustomObject]@{ File = $rel; Line = $i + $x + 1; Chars = $c.Length }) }
                if ($exempt) { continue }
                foreach ($k in $prose.Keys)
                {
                    if ($k -eq 'MEASURED' -and -not $chkMeasured) { continue }
                    if ($k -eq 'STORY'    -and -not $chkStory)    { continue }
                    if ($k -eq 'WHY'      -and -not $chkWhy)      { continue }
                    if ($c -match $prose[$k])
                    {
                        [void]$proseHit.Add([PSCustomObject]@{ File = $rel; Line = $i + $x + 1; Kind = $k
                            Text = $c.Substring(0, [math]::Min(60, $c.Length)) })
                        break
                    }
                }
                # restating the code: a long identifier of the NEXT code line also appears in the comment
                $j = $i + $run
                while ($j -lt $n -and ($L[$j].Trim() -eq '' -or $L[$j].Trim().StartsWith('//'))) { $j++ }
                if ($j -lt $n)
                {
                    $srcLine = ($L[$j] -replace '//.*$', '')
                    foreach ($m in [regex]::Matches($c, '[A-Za-z_][A-Za-z0-9_]{4,}'))
                    {
                        $tok = $m.Value
                        if ($stop -contains $tok) { continue }
                        if ($srcLine -match ('\b' + [regex]::Escape($tok) + '\b'))
                        {
                            [void]$repeat.Add([PSCustomObject]@{ File = $rel; Line = $i + $x + 1; Token = $tok
                                Text = $c.Substring(0, [math]::Min(48, $c.Length)) })
                            break
                        }
                    }
                }
            }
            $i += $run
            continue
        }

        if ($t -eq '') { $i++; continue }

        # ---- /** ... */ block: UHT turns it into the same hover text, so it obeys the same budget ----
        if ($t.StartsWith('/**'))
        {
            $run = 1
            if (-not $t.Contains('*/'))
            {
                while (($i + $run) -lt $n -and -not $L[$i + $run].Contains('*/')) { $run++ }
                $run++
            }
            # the comment must sit IMMEDIATELY above the macro: UHT ignores it if a blank line separates them
            $k2 = $i + $run
            if ($k2 -lt $n -and $L[$k2] -match 'UPROPERTY\s*\(' -and $run -gt $MaxVarCmt)
            {
                [void]$varCmt.Add([PSCustomObject]@{ File = $rel; Line = $i + 1; Lines = $run
                    Head = ($t -replace '^/?\*+\s*', '') })
            }
            $i += $run
            continue
        }

        # ---- function probe (same probe as complexity.ps1, plus a walk-back for multi-line
        #      signatures so the name and the span are the real ones) ----
        $isSig = ($depth -le 1) -and $t.Contains('(') -and
                 ($t -match '\)\s*(const)?\s*(override)?\s*(noexcept)?\s*$') -and
                 ($t -notmatch $banned) -and ($t -notmatch ';$') -and
                 ($t -notmatch '\]\s*\(') -and ($t -notmatch '^(//|\*|/\*)')
        if ($isSig -and ($i + 1) -lt $n)
        {
            $j = $i + 1
            while ($j -lt $n -and $L[$j].Trim() -eq '') { $j++ }
            if ($j -lt $n -and $L[$j].Trim().StartsWith('{'))
            {
                $sigStart = $i
                $nameLine = $i
                if (-not $t.Contains('('))
                {
                    for ($b = 1; $b -le 6 -and ($i - $b) -ge 0; $b++)
                    {
                        if ($L[$i - $b].Contains('(')) { $nameLine = $i - $b; $sigStart = $i - $b; break }
                    }
                }
                $namePart = ($L[$nameLine] -split '\(')[0].Trim()
                $name = ($namePart -split '\s+')[-1]

                $bodyRoot = $depth
                $fnCmt = 0; $k = $j
                while ($k -lt $n)
                {
                    $codeLine = ($L[$k] -replace '//.*$', '').Trim()
                    if ($L[$k].Trim().StartsWith('//')) { $fnCmt++ }
                    $depth += ([regex]::Matches($codeLine, '\{')).Count - ([regex]::Matches($codeLine, '\}')).Count
                    if ($depth -le $bodyRoot) { break }
                    $k++
                }
                $fnLines = ($k + 1) - $sigStart
                $fnPct = [math]::Round(100.0 * $fnCmt / [math]::Max(1, $fnLines))
                if ($fnCmt -gt 0)
                {
                    [void]$fns.Add([PSCustomObject]@{ File = $rel; Line = $sigStart + 1; Func = $name
                        Cmt = $fnCmt; Lines = $fnLines; Pct = $fnPct })
                }
                $i = $k + 1
                continue
            }
        }

        $depth += ([regex]::Matches($t, '\{')).Count - ([regex]::Matches($t, '\}')).Count
        $i++
    }

    $fileRows.Add([PSCustomObject]@{ File = $rel; Ext = $f.Extension; Lines = $n; Cmt = $cmt; Code = $code
        Banners = $bannerLen; Pct = [math]::Round(100.0 * $cmt / [math]::Max(1, $cmt + $code)) }) | Out-Null
    $allCmt += $cmt; $allCode += $code
    if ($f.Extension -eq '.h') { $allCmtH += $cmt; $allCodeH += $code } else { $allCmtC += $cmt; $allCodeC += $code }
}

# ---- stage 3: the plan (dry run by default) and, with -Apply, the edits ----
$planRows = New-Object System.Collections.ArrayList
foreach ($p in $ops.Keys)
{
    foreach ($o in @($ops[$p]))
    {
        $txt = '<empty // line>'
        if ($o.Kind -eq 'WRAP') { $txt = $o.Raw.Trim() }
        elseif ($o.Kind -eq 'MOVE') { $txt = ($o.Lines[0].Trim() -replace '^//\s*', '') }
        [void]$planRows.Add([PSCustomObject]@{ Op = $o.Kind; File = [IO.Path]::GetFileName($p)
            Line = $o.Index + 1; Text = $txt })
    }
}
$nMove = @($planRows | Where-Object { $_.Op -eq 'MOVE' }).Count
$nDel  = @($planRows | Where-Object { $_.Op -eq 'DEL' }).Count
$nWrap = @($planRows | Where-Object { $_.Op -eq 'WRAP' }).Count
$applied = 0
$histFiles = New-Object System.Collections.ArrayList
$refused = New-Object System.Collections.ArrayList
if ($Apply -and $opCount -gt 0)
{
    foreach ($p in $ops.Keys)
    {
        $bytes = [IO.File]::ReadAllBytes($p)
        $hasBom = ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF)
        $raw = [IO.File]::ReadAllText($p, [Text.Encoding]::UTF8)
        $nl = if ($raw.Contains("`r`n")) { "`r`n" } else { "`n" }
        $lines = [IO.File]::ReadAllLines($p, [Text.Encoding]::UTF8)
        $rp = $p.Substring($Path.Length).TrimStart('\')
        $seg = @(($rp -split '\\') | Where-Object { $_ -notmatch '\.(h|cpp)$' })
        $modName = if ($seg.Count -eq 0) { 'Misc' }
                   elseif ($seg.Count -ge 2 -and $seg[0] -eq 'SubSystem') { $seg[1] }
                   else { $seg[0] }
        $newLines = New-Object System.Collections.ArrayList
        for ($i = 0; $i -lt $lines.Count; $i++)
        {
            $mine = @($ops[$p] | Where-Object { $_.Index -eq $i })
            if ($mine.Count -eq 0) { [void]$newLines.Add($lines[$i]); continue }
            $o = $mine[0]
            if ($o.Kind -eq 'DEL') { $applied++; continue }
            if ($o.Kind -eq 'WRAP')
            {
                $body = $o.Raw.Trim()
                $indent = $o.Raw.Substring(0, $o.Raw.Length - $o.Raw.TrimStart().Length)
                $cut = $body.LastIndexOf(' ', [math]::Min($MaxLine, $body.Length - 1))
                if ($cut -lt 8) { $cut = [math]::Min($MaxLine, $body.Length - 1) }
                [void]$newLines.Add($indent + $body.Substring(0, $cut).TrimEnd())
                [void]$newLines.Add($indent + '//   ' + $body.Substring($cut).TrimStart())
                $applied++
                continue
            }
            # MOVE: the record goes to contracts/history/<module>.history.md, the code drops it
            $hist = Join-Path $histDir "$modName.history.md"
            if (-not (Test-Path -LiteralPath $hist))
            {
                [IO.File]::WriteAllText($hist, "# $modName history - records moved out of the code by comments.ps1.`r`n`r`n",
                    (New-Object Text.UTF8Encoding($true)))
                [void]$histFiles.Add("$modName.history.md")
            }
            $bodyTxt = (($o.Lines | ForEach-Object { $_ -replace '^\s*//\s?', '' }) -join "`r`n")
            $entry = "## $rp`:$($i + 1)  (moved " + (Get-Date -Format 'yyyy-MM-dd') + ")`r`n`r`n$bodyTxt`r`n`r`n"
            [IO.File]::AppendAllText($hist, $entry, (New-Object Text.UTF8Encoding($false)))
            $i += $o.Run - 1
            $applied++
        }
        $newText = ($newLines -join $nl) + $nl
        # SAFETY GATE: never write a file whose code did not survive. (A single wrong variable name
        # once overwrote two headers with an empty line - this refuses that class of bug outright.)
        $codeLines = @($lines | Where-Object { $tx = $_.Trim(); $tx -ne '' -and -not $tx.StartsWith('//') })
        $kept = 0
        foreach ($cl in $codeLines) { if ($newText.Contains($cl.Trim())) { $kept++ } }
        if ($codeLines.Count -gt 0 -and $kept -lt [math]::Floor($codeLines.Count * 0.8))
        {
            [void]$refused.Add($p)
            continue
        }
        [IO.File]::WriteAllText($p, $newText, (New-Object Text.UTF8Encoding($hasBom)))
    }
}

# ---- report ----
$badFn  = @($fns | Where-Object { $_.Pct -gt $MaxFnPct } | Sort-Object Pct -Descending)
$badF   = @($fileRows | Where-Object {
             $_.Lines -ge $MinLines -and
             (($_.Ext -eq '.h'   -and $_.Pct -gt $MaxHeaderPct) -or
              ($_.Ext -eq '.cpp' -and $_.Pct -gt $MaxCppPct)) } | Sort-Object Pct -Descending)
$r = New-Object System.Collections.ArrayList
[void]$r.Add("=== comments.ps1  scanned: $Path")
[void]$r.Add(("files {0}   comment lines {1} / code lines {2} = {3}%   (.h {4}% / .cpp {5}%)" -f $files.Count, $allCmt, $allCode,
    [math]::Round(100.0 * $allCmt / [math]::Max(1, $allCmt + $allCode)),
    [math]::Round(100.0 * $allCmtH / [math]::Max(1, $allCmtH + $allCodeH)),
    [math]::Round(100.0 * $allCmtC / [math]::Max(1, $allCmtC + $allCodeC))))
[void]$r.Add("budgets: banner<=$MaxBanner  block<=$MaxBlock  line<=$MaxLine  fn<=$MaxFnPct%  file .h<=$MaxHeaderPct% .cpp<=$MaxCppPct% (files >=$MinLines lines)")
[void]$r.Add("note: budgets are a FIRST-PASS sieve - clean a round, then tighten them one step and run again.")
[void]$r.Add("")
[void]$r.Add("--- A. functions whose comments dominate (Pct>$MaxFnPct) : $($badFn.Count) ---")
[void]$r.Add(($badFn | Select-Object -First 25 | Format-Table File, Line, Func, Cmt, Lines, Pct -AutoSize | Out-String -Width 160))
[void]$r.Add("--- B. blocks > $MaxBlock lines (file banner excluded) : $($blocks.Count) ---")
[void]$r.Add(($blocks | Sort-Object Lines -Descending | Select-Object -First 25 | Format-Table File, Line, Lines, Head -AutoSize | Out-String -Width 170))
[void]$r.Add("--- C. file banners > $MaxBanner lines : $($banners.Count) ---")
[void]$r.Add(($banners | Sort-Object Lines -Descending | Select-Object -First 20 | Format-Table File, Lines, Head -AutoSize | Out-String -Width 170))
[void]$r.Add("--- D. prose the standard says must not stay (MEASURED/STORY/WHY) : $($proseHit.Count) ---")
[void]$r.Add(($proseHit | Sort-Object Kind | Select-Object -First 30 | Format-Table File, Line, Kind, Text -AutoSize | Out-String -Width 170))
[void]$r.Add("--- E. possible restating (comment repeats an identifier of the next code line) : $($repeat.Count) ---")
[void]$r.Add(($repeat | Select-Object -First 20 | Format-Table File, Line, Token, Text -AutoSize | Out-String -Width 170))
[void]$r.Add("--- F. single comment lines > $MaxLine chars : $($longs.Count) ---")
[void]$r.Add(($longs | Sort-Object Chars -Descending | Select-Object -First 15 | Format-Table File, Line, Chars -AutoSize | Out-String -Width 160))
[void]$r.Add("--- G. files over budget : $($badF.Count) ---")
[void]$r.Add(($badF | Format-Table File, Ext, Lines, Cmt, Code, Pct -AutoSize | Out-String -Width 160))
[void]$r.Add("--- V. variable comments longer than $MaxVarCmt line (this is the UPROPERTY hover text) : $($varCmt.Count) ---")
[void]$r.Add(($varCmt | Sort-Object Lines -Descending | Select-Object -First 25 | Format-Table File, Line, Lines, Head -AutoSize | Out-String -Width 175))
if ($Fix)
{
[void]$r.Add("--- P. fix plan (stage 3) : $opCount ops = MOVE $nMove / DEL $nDel / WRAP $nWrap ($(if ($Apply) { 'APPLIED' } else { 'dry run - add -Apply to write' })) ---")
    [void]$r.Add(($planRows | Select-Object -First 40 | Format-Table Op, File, Line, Text -AutoSize | Out-String -Width 175))
    if ($Apply)
    {
        [void]$r.Add("applied $applied ops in $($ops.Keys.Count) files; history files touched: $(@($histFiles).Count)")
        if (@($refused).Count -gt 0)
        {
            [void]$r.Add("REFUSED by the safety gate (code did not survive the rewrite): $(@($refused).Count)")
            [void]$r.Add((@($refused) -join "`n"))
        }
    }
    if ($noMoveWhy) { [void]$r.Add("note: $noMoveWhy") }
}

if ($Out) { [IO.File]::WriteAllLines($Out, $r, (New-Object Text.UTF8Encoding($true))); "report written: $Out" }
else { $r | ForEach-Object { $_ } }
