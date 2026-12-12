[CmdletBinding()]
param(
    [ValidateSet('1a', '1b', '1d')]
    [string]$Stage = '1d',
    [int]$ProcessId = 0
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$config = Get-Content -LiteralPath (Join-Path $root 'local.json') -Raw | ConvertFrom-Json
$game = $config.gameRoot
$probe = Join-Path $game 'Mods/kcd2_dice_advisor/KCSE/Plugins'
$destination = Join-Path $root ('logs/probe-' + $Stage + '-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path $destination | Out-Null

$jsonPath = Join-Path $probe 'kcd2_dice_advisor.jsonl'
$run = $null
if (Test-Path -LiteralPath $jsonPath -PathType Leaf) {
    $rows = @(Get-Content -LiteralPath $jsonPath -Encoding UTF8 | ForEach-Object {
        try {
            [pscustomobject]@{ Line = $_; Data = ($_ | ConvertFrom-Json -ErrorAction Stop) }
        } catch {
            Write-Warning 'Skipped malformed JSONL line; see the full copy.'
        }
    })
    $run = $rows | Where-Object {
        $_.Data.event -eq 'load_begin' -and (!$ProcessId -or $_.Data.pid -eq $ProcessId)
    } | Select-Object -Last 1
    Copy-Item -LiteralPath $jsonPath -Destination (Join-Path $destination 'kcd2_dice_advisor.full.jsonl')
    if ($run) {
        $ProcessId = $run.Data.pid
        $rows | Where-Object { $_.Data.pid -eq $ProcessId -and $_.Data.utc -ge $run.Data.utc } |
            ForEach-Object { $_.Line } |
            Set-Content -LiteralPath (Join-Path $destination 'kcd2_dice_advisor.jsonl') -Encoding UTF8
        Write-Output "Collected probe run PID $ProcessId, starting $($run.Data.utc)."
    } else {
        Write-Warning 'No matching probe load_begin; only the full JSONL was collected.'
    }
} else {
    Write-Warning "Probe JSONL missing: $jsonPath"
}

$textPath = Join-Path $probe 'kcd2_dice_advisor.log'
if (Test-Path -LiteralPath $textPath -PathType Leaf) {
    Copy-Item -LiteralPath $textPath -Destination (Join-Path $destination 'kcd2_dice_advisor.full.log')
    if ($run) {
        Get-Content -LiteralPath $textPath -Encoding UTF8 |
            Where-Object { $_ -match "^([^ ]+) pid=$ProcessId " -and $Matches[1] -ge $run.Data.utc } |
            Set-Content -LiteralPath (Join-Path $destination 'kcd2_dice_advisor.log') -Encoding UTF8
    }
} else {
    Write-Warning "Probe text log missing: $textPath"
}

$kcseLog = Join-Path $game 'KCSE/logs/KCSE.log'
if (Test-Path -LiteralPath $kcseLog -PathType Leaf) {
    Copy-Item -LiteralPath $kcseLog -Destination $destination
    Write-Output 'Collected current KCSE.log. Its format has no PID.'
} else {
    Write-Warning "KCSE log missing: $kcseLog"
}

$autoDice = Join-Path $game 'Mods/theatrical_autodice'
$autoLog = Join-Path $autoDice 'KCSE/Plugins/kcd2_autodice.log'
if (Test-Path -LiteralPath $autoLog -PathType Leaf) {
    Copy-Item -LiteralPath $autoLog -Destination $destination
} elseif (!(Test-Path -LiteralPath $autoDice)) {
    Write-Output 'AutoDice is outside Mods; its log is not expected for this run.'
} else {
    Write-Warning "AutoDice is in Mods but its log is missing: $autoLog"
}
Write-Output "Log directory: $destination"
