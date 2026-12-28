<#
Sweep driver: probe the first pick card of the top N uncovered shapes with both policies, update the issue ledger,
emit xfail scenarios, run every emitted scenario through scenario_runner (a scenario that passes is deleted and logged),
and write a summary.

  powershell -File tests/sim/probe_sweep.ps1 -Build <build dir> -Picks <card-picks.tsv> -Shapes <card-shapes.tsv> `
      -Cards <FORGE_CARDSFOLDER> -N 30 -Summary <summary.md> [-Known "Urza's Saga|2", "Tree of Perdition"] [-TimeoutSec 60]
  powershell -File tests/sim/probe_sweep.ps1 -Build <build dir> -Cards <FORGE_CARDSFOLDER> -CardList <file> -Summary <summary.md>

Picks come from card_shape_driver (CARD_PICKS_TSV; the greedy cover, so each pick's first newly covered shape is its
shape). A card already in the ledger is skipped unless it is a -Known case. -Known entries are "Card" or "Card|lore".
-CardList <file> (one card name per line, blank lines and #-comments ignored) probes exactly those cards instead of the
picks; -Picks and -Shapes are then optional. Triggers that never fire are listed in the summary's trigger_silent section.
#>
param(
    [Parameter(Mandatory)] [string]$Build,
    [string]$Picks = '',
    [string]$Shapes = '',
    [string]$CardList = '',
    [Parameter(Mandatory)] [string]$Cards,
    [Parameter(Mandatory)] [string]$Summary,
    [int]$N = 30,
    [string[]]$Known = @(),
    [int]$TimeoutSec = 60,
    [string]$LedgerPath = '',
    [string]$FoundDir = '',
    [string[]]$Policies = @('first', 'alt'),
    [string]$Repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
)
$ErrorActionPreference = 'Stop'
if (-not $CardList -and (-not $Picks -or -not $Shapes)) { throw 'give -Picks and -Shapes, or -CardList' }
if ($CardList -and -not (Test-Path $CardList)) { throw "-CardList file not found: $CardList" }
$sim = Join-Path $Build 'tests\sim\sim_runner.exe'
$scn = Join-Path $Build 'tests\scenarios\scenario_runner.exe'
$ledger = if ($LedgerPath) { $LedgerPath } else { Join-Path $Repo 'tests\sim\issues.jsonl' }
$found = if ($FoundDir) { $FoundDir } else { Join-Path $Repo 'tests\scenarios\found' }
if ($FoundDir -and -not (Test-Path $found)) { New-Item -ItemType Directory $found | Out-Null }
$env:FORGE_CARDSFOLDER = $Cards

# Windows PowerShell 5.1 turns a native command's stderr into a terminating error under 'Stop' when it is redirected
# with 2>&1: run native calls with 'Continue' and flatten the error records to plain text.
function Invoke-Native([string]$exe, [string[]]$arguments) {
    $saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $text = (& $exe @arguments 2>&1 | ForEach-Object { "$_" }) -join "`n"
        [pscustomobject]@{ Output = $text; ExitCode = $LASTEXITCODE }
    } catch {
        [pscustomobject]@{ Output = "invoke error: $($_.Exception.Message)"; ExitCode = -1 }
    } finally {
        $ErrorActionPreference = $saved
    }
}

function Read-Ledger {
    if (-not (Test-Path $ledger)) { return @() }
    @(Get-Content $ledger -Encoding UTF8 | Where-Object { $_.Trim() } | ForEach-Object { $_ | ConvertFrom-Json } | Where-Object { $_ -and $_.id })
}
$before = Read-Ledger
$seen = @{}
foreach ($e in $before) { foreach ($c in $e.cards) { $seen[$c] = $true } }
$beforeIds = @{}
foreach ($e in $before) { $beforeIds[$e.id] = $true }
$foundBefore = @{}
if (Test-Path $found) { Get-ChildItem $found -Filter *.json | ForEach-Object { $foundBefore[$_.Name] = $true } }

# The picks' file column names each card's script (double-faced, split and adventure cards live in a file named after every face).
$pickFile = @{}
$hdr = if ($Picks) { (Get-Content $Picks -Encoding UTF8 -TotalCount 1) -split "`t" } else { @() }
$fileCol = if ($Picks) { [array]::IndexOf($hdr, 'file') } else { -1 }
if ($fileCol -ge 0) {
    foreach ($row in (Get-Content $Picks -Encoding UTF8 | Select-Object -Skip 1)) {
        $f = $row -split "`t"
        if ($f.Count -gt $fileCol -and $f[$fileCol]) { $pickFile[$f[1]] = $f[$fileCol].Substring(0, 1) + "/" + $f[$fileCol] }
    }
}

# Work list: known cases first, then the first N unseen picks (rank order).
$work = New-Object System.Collections.ArrayList
$names = @{}
foreach ($k in $Known) {
    $p = $k -split '\|'
    $lore = 0; if ($p.Count -gt 1) { $lore = [int]$p[1] }
    [void]$work.Add([pscustomobject]@{ Card = $p[0]; Lore = $lore; Why = 'known'; File = $pickFile[$p[0]] }); $names[$p[0]] = $true
}
$taken = 0
$pickRows = if ($CardList) { @() } else { @(Get-Content $Picks -Encoding UTF8 | Select-Object -Skip 1) }
if ($CardList) {
    # An explicit list: every card is probed, ledger or not.
    foreach ($line in (Get-Content $CardList -Encoding UTF8)) {
        $name = $line.Trim()
        if (-not $name -or $name.StartsWith('#') -or $names.ContainsKey($name)) { continue }
        [void]$work.Add([pscustomobject]@{ Card = $name; Lore = 0; Why = 'list'; File = $pickFile[$name] })
        $names[$name] = $true; $taken++
    }
}
foreach ($row in $pickRows) {
    if ($taken -ge $N) { break }
    $f = $row -split "`t"
    $card = $f[1]
    if ($names.ContainsKey($card) -or $seen.ContainsKey($card)) { continue }
    [void]$work.Add([pscustomobject]@{ Card = $card; Lore = 0; Why = 'pick ' + $f[0]; File = $pickFile[$card] })
    $names[$card] = $true; $taken++
}

function Invoke-Probe($card, $policy, $lore, $file) {
    $argList = @('--probe-card', "`"$card`"", '--policy', $policy, '--seed', '1', '--cards', "`"$Cards`"",
        '--ledger', "`"$ledger`"", '--emit-scenario', "`"$found`"")
    if ($Shapes) { $argList += @('--shapes', "`"$Shapes`"") }
    if ($file) { $argList += @('--probe-file', "`"$file`"") }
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
    foreach ($policy in $Policies) {
        $r = Invoke-Probe $w.Card $policy $w.Lore $w.File
        $results += [pscustomobject]@{ Card = $w.Card; Policy = $policy; Why = $w.Why; Outcome = $r.outcome; Detail = [string]$r.detail; RewindVotes = [int]$r.rewind_votes
            Silent = @($r.triggers_silent | Where-Object { $_ }); Unexercised = @($r.triggers_unexercised | Where-Object { $_ }) }
        Write-Host ("{0,-40} {1,-5} {2}" -f $w.Card, $policy, $r.outcome)
    }
}

# Run every emitted scenario. Only a real pass (the runner says the xfail scenario passes) is not a bug: delete it and its
# ledger link. A FAIL, runner error, crash or empty output keeps the scenario and is reported.
$emitted = @()
if (Test-Path $found) { $emitted = @(Get-ChildItem $found -Filter *.json | Where-Object { -not $foundBefore.ContainsKey($_.Name) }) }
$kept = @(); $dropped = @(); $problems = @()
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('probe_sweep_' + $PID)
foreach ($f in $emitted) {
    # scenario_runner takes a folder: play the file alone.
    Remove-Item $tmp -Recurse -ErrorAction SilentlyContinue
    New-Item -ItemType Directory $tmp | Out-Null
    Copy-Item $f.FullName $tmp
    $run = Invoke-Native $scn @('--dir', $tmp, '--cards', $Cards)
    $log = [string]$run.Output
    if ($log -match '\[  XFAIL   \]') { $kept += $f.Name }
    elseif ($log -match 'but passes: remove "xfail"') {
        $dropped += $f.Name
        Remove-Item $f.FullName
        $rel = "tests/scenarios/found/$($f.Name)"
        # the ledger entry loses its scenario link (its signature stays until someone re-probes it)
        # Edit the raw lines: parsing and re-serializing every entry rewrote first_seen (date objects) and shapes. Entries merge by id,
        # so each line other than the one whose scenario was dropped stays byte for byte as it was.
        $lines = @(Get-Content $ledger -Encoding UTF8 | Where-Object { $_.Trim() } | ForEach-Object {
            $raw = $_
            $e = $raw | ConvertFrom-Json
            if (-not ($e -and $e.id)) { return }  # a stray {"id":null} line crashed the summary step and the next sweep (2026-12-27)
            if ($e.PSObject.Properties['scenario'] -and ([string]$e.scenario -replace '\\', '/').EndsWith($rel)) {
                $raw = [regex]::Replace($raw, ',"scenario":(null|"(?:[^"\\]|\\.)*")', '')
            }
            $raw
        })
        [IO.File]::WriteAllLines($ledger, [string[]]$lines, (New-Object Text.UTF8Encoding($false)))
    } else {
        $kept += $f.Name
        $why = if (-not $log.Trim()) { "no output (exit $($run.ExitCode))" } else { ($log -split "`n" | Where-Object { $_ -match 'FAILED|error|Error' } | Select-Object -First 1) }
        $problems += "$($f.Name): $why"
    }
}
Remove-Item $tmp -Recurse -ErrorAction SilentlyContinue

$after = Read-Ledger
$new = @($after | Where-Object { -not $beforeIds.ContainsKey($_.id) })
$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine("# Probe sweep summary ($(Get-Date -Format s))")
[void]$sb.AppendLine("Probed $($work.Count) cards x 2 policies ($taken picks + $($Known.Count) known).")
[void]$sb.AppendLine("## Outcomes")
foreach ($g in ($results | Group-Object Outcome | Sort-Object Count -Descending)) { [void]$sb.AppendLine("- $($g.Name): $($g.Count)") }
# An undo that asked the other seats to approve a rewind is a bug (#2863) the probe votes past; keep it visible.
$rewinds = @($results | Where-Object { $_.RewindVotes -gt 0 })
if ($rewinds.Count) {
    [void]$sb.AppendLine("Rewind votes approved by the probe (#2863): $(($rewinds | Measure-Object RewindVotes -Sum).Sum) in $($rewinds.Count) probes")
}
# A card the probe counts as automated whose trigger never fired after the events the probe can cause (hidden failures).
$silent = @($results | Where-Object { $_.Silent.Count })
[void]$sb.AppendLine("## trigger_silent ($($silent.Count) probes)")
foreach ($r in $silent) {
    foreach ($d in $r.Silent) {
        $mode = ($d -split ' ', 2)[0]
        [void]$sb.AppendLine("- card: $($r.Card) [$($r.Policy)] mode: $mode detail: $d")
    }
}
$unex = @($results | Where-Object { $_.Policy -eq 'first' -and $_.Unexercised.Count } | ForEach-Object { $_.Unexercised } | ForEach-Object { ($_ -split ':')[0] } | Group-Object | Sort-Object Count -Descending)
[void]$sb.AppendLine("## Trigger modes left unexercised")
foreach ($g in $unex) { [void]$sb.AppendLine("- $($g.Count) x $($g.Name)") }
[void]$sb.AppendLine("## Crash / hang / stall")
foreach ($r in ($results | Where-Object { $_.Outcome -in 'crash', 'hang', 'stall' })) {
    [void]$sb.AppendLine("- $($r.Card) [$($r.Policy)] $($r.Outcome): $($r.Detail)")
}
# Manual: the engine leaves these to the player by design. Not bugs, and not in the ledger: a to-do list, grouped by reason.
$manual = @($results | Where-Object { $_.Outcome -eq 'manual' })
[void]$sb.AppendLine("## Manual, left to the player ($($manual.Count) probes)")
foreach ($g in ($manual | Group-Object Detail | Sort-Object Count -Descending)) {
    $names = @($g.Group | ForEach-Object Card | Select-Object -Unique)
    [void]$sb.AppendLine("- $($names.Count) cards: $($g.Name) (e.g. $(($names | Select-Object -First 3) -join ', '))")
}
[void]$sb.AppendLine("## New ledger signatures ($($new.Count))")
foreach ($e in $new) { [void]$sb.AppendLine("- $($e.id) $($e.class) $($e.api): $($e.detail) (e.g. $($e.cards[0]))") }
[void]$sb.AppendLine("## Scenarios")
[void]$sb.AppendLine("Emitted $($emitted.Count), kept (XFAIL) $($kept.Count), dropped (passed) $($dropped.Count), kept with a problem $($problems.Count)")
foreach ($d in $dropped) { [void]$sb.AppendLine("- dropped: $d") }
foreach ($p in $problems) { [void]$sb.AppendLine("- kept, NOT xfail (failed, errored or no output): $p") }
[void]$sb.AppendLine("## All probes")
foreach ($r in $results) { [void]$sb.AppendLine("- $($r.Card) [$($r.Policy), $($r.Why)] $($r.Outcome) $($r.Detail)") }
Set-Content -Path $Summary -Value $sb.ToString() -Encoding UTF8
# One tab-separated line per probe with its full detail (a summary line's "[first, list]" tag is easy to mis-parse).
$tsv = @('card' + "`t" + 'policy' + "`t" + 'outcome' + "`t" + 'detail')
foreach ($r in $results) { $tsv += (($r.Card, $r.Policy, $r.Outcome, (($r.Detail -replace '[\t\r\n]+', ' ').Trim())) -join "`t") }
[IO.File]::WriteAllLines(([IO.Path]::ChangeExtension($Summary, 'details.tsv')), [string[]]$tsv, (New-Object Text.UTF8Encoding($false)))
Write-Host "summary: $Summary"
