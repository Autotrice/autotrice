<#
Sweep driver: probe the first pick card of the top N uncovered shapes with both policies, update the issue ledger,
emit xfail scenarios, run every emitted scenario through scenario_runner (a scenario that passes is deleted and logged),
and write a summary.

  powershell -File tests/sim/probe_sweep.ps1 -Build <build dir> -Picks <card-picks.tsv> -Shapes <card-shapes.tsv> `
      -Cards <FORGE_CARDSFOLDER> -N 30 -Summary <summary.md> [-Known "Urza's Saga|2", "Tree of Perdition"] [-TimeoutSec 60]

Picks come from card_shape_driver (CARD_PICKS_TSV; the greedy cover, so each pick's first newly covered shape is its
shape). A card already in the ledger is skipped unless it is a -Known case. -Known entries are "Card" or "Card|lore".
#>
param(
    [Parameter(Mandatory)] [string]$Build,
    [Parameter(Mandatory)] [string]$Picks,
    [Parameter(Mandatory)] [string]$Shapes,
    [Parameter(Mandatory)] [string]$Cards,
    [Parameter(Mandatory)] [string]$Summary,
    [int]$N = 30,
    [string[]]$Known = @(),
    [int]$TimeoutSec = 60,
    [string]$Repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
)
$ErrorActionPreference = 'Stop'
$sim = Join-Path $Build 'tests\sim\sim_runner.exe'
$scn = Join-Path $Build 'tests\scenarios\scenario_runner.exe'
$ledger = Join-Path $Repo 'tests\sim\issues.jsonl'
$found = Join-Path $Repo 'tests\scenarios\found'
$env:FORGE_CARDSFOLDER = $Cards

function Read-Ledger {
    if (-not (Test-Path $ledger)) { return @() }
    @(Get-Content $ledger -Encoding UTF8 | Where-Object { $_.Trim() } | ForEach-Object { $_ | ConvertFrom-Json })
}
$before = Read-Ledger
$seen = @{}
foreach ($e in $before) { foreach ($c in $e.cards) { $seen[$c] = $true } }
$beforeIds = @{}
foreach ($e in $before) { $beforeIds[$e.id] = $true }
$foundBefore = @{}
if (Test-Path $found) { Get-ChildItem $found -Filter *.json | ForEach-Object { $foundBefore[$_.Name] = $true } }

# Work list: known cases first, then the first N unseen picks (rank order).
$work = New-Object System.Collections.ArrayList
$names = @{}
foreach ($k in $Known) {
    $p = $k -split '\|'
    $lore = 0; if ($p.Count -gt 1) { $lore = [int]$p[1] }
    [void]$work.Add([pscustomobject]@{ Card = $p[0]; Lore = $lore; Why = 'known' }); $names[$p[0]] = $true
}
$taken = 0
foreach ($row in (Get-Content $Picks -Encoding UTF8 | Select-Object -Skip 1)) {
    if ($taken -ge $N) { break }
    $f = $row -split "`t"
    $card = $f[1]
    if ($names.ContainsKey($card) -or $seen.ContainsKey($card)) { continue }
    [void]$work.Add([pscustomobject]@{ Card = $card; Lore = 0; Why = 'pick ' + $f[0] })
    $names[$card] = $true; $taken++
}

function Invoke-Probe($card, $policy, $lore) {
    $argList = @('--probe-card', "`"$card`"", '--policy', $policy, '--seed', '1', '--cards', "`"$Cards`"",
        '--ledger', "`"$ledger`"", '--shapes', "`"$Shapes`"", '--emit-scenario', "`"$found`"")
    if ($lore -gt 0) { $argList += @('--probe-lore', $lore) }
    $out = [IO.Path]::GetTempFileName()
    $proc = Start-Process -FilePath $sim -ArgumentList $argList -NoNewWindow -PassThru -RedirectStandardOutput $out `
        -RedirectStandardError "$out.err"
    if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
        try { $proc.Kill($true) } catch {}
        $r = [pscustomobject]@{ card = $card; policy = $policy; outcome = 'hang'; detail = "no result within ${TimeoutSec}s (killed)" }
    } else {
        $line = Get-Content $out -Encoding UTF8 | Where-Object { $_.StartsWith('{') } | Select-Object -Last 1
        if ($line) { $r = $line | ConvertFrom-Json }
        else {
            $err = (Get-Content "$out.err" -ErrorAction SilentlyContinue | Select-Object -First 1)
            $r = [pscustomobject]@{ card = $card; policy = $policy; outcome = 'crash'; detail = "exit $($proc.ExitCode), no result line. $err" }
        }
    }
    Remove-Item $out, "$out.err" -ErrorAction SilentlyContinue
    $r
}

$results = @()
foreach ($w in $work) {
    foreach ($policy in 'first', 'alt') {
        $r = Invoke-Probe $w.Card $policy $w.Lore
        $results += [pscustomobject]@{ Card = $w.Card; Policy = $policy; Why = $w.Why; Outcome = $r.outcome; Detail = [string]$r.detail }
        Write-Host ("{0,-40} {1,-5} {2}" -f $w.Card, $policy, $r.outcome)
    }
}

# Run every emitted scenario; one that passes is not a bug: delete and log it.
$emitted = @()
if (Test-Path $found) { $emitted = @(Get-ChildItem $found -Filter *.json | Where-Object { -not $foundBefore.ContainsKey($_.Name) }) }
$kept = @(); $dropped = @()
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('probe_sweep_' + $PID)
foreach ($f in $emitted) {
    # scenario_runner takes a folder: play the file alone.
    Remove-Item $tmp -Recurse -ErrorAction SilentlyContinue
    New-Item -ItemType Directory $tmp | Out-Null
    Copy-Item $f.FullName $tmp
    $log = & $scn --dir $tmp --cards $Cards 2>&1 | Out-String
    if ($log -match '\[  XFAIL   \]') { $kept += $f.Name }
    else { $dropped += $f.Name; Remove-Item $f.FullName }
}
Remove-Item $tmp -Recurse -ErrorAction SilentlyContinue

$after = Read-Ledger
$new = @($after | Where-Object { -not $beforeIds.ContainsKey($_.id) })
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("# Probe sweep summary ($(Get-Date -Format s))")
[void]$sb.AppendLine("Probed $($work.Count) cards x 2 policies ($taken picks + $($Known.Count) known).")
[void]$sb.AppendLine("## Outcomes")
foreach ($g in ($results | Group-Object Outcome | Sort-Object Count -Descending)) { [void]$sb.AppendLine("- $($g.Name): $($g.Count)") }
[void]$sb.AppendLine("## Crash / hang / stall")
foreach ($r in ($results | Where-Object { $_.Outcome -in 'crash', 'hang', 'stall' })) {
    [void]$sb.AppendLine("- $($r.Card) [$($r.Policy)] $($r.Outcome): $($r.Detail)")
}
[void]$sb.AppendLine("## New ledger signatures ($($new.Count))")
foreach ($e in $new) { [void]$sb.AppendLine("- $($e.id) $($e.class) $($e.api): $($e.detail) (e.g. $($e.cards[0]))") }
[void]$sb.AppendLine("## Scenarios")
[void]$sb.AppendLine("Emitted $($emitted.Count), kept (XFAIL) $($kept.Count), dropped (passed) $($dropped.Count)")
foreach ($d in $dropped) { [void]$sb.AppendLine("- dropped: $d") }
[void]$sb.AppendLine("## All probes")
foreach ($r in $results) { [void]$sb.AppendLine("- $($r.Card) [$($r.Policy), $($r.Why)] $($r.Outcome) $($r.Detail)") }
Set-Content -Path $Summary -Value $sb.ToString() -Encoding UTF8
Write-Host "summary: $Summary"
