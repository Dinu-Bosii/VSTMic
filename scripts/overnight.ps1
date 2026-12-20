#Requires -Version 7.0
param(
    [ValidateRange(1,259200)][int]$Seconds = 28800,
    [ValidateRange(1,3600)][int]$Interval = 30,
    [string]$RunId
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$bin = Join-Path $root 'build/windows/bin/Release'
foreach ($file in 'dsp_test.exe','VSTMic.Plugin.exe','VSTMic.json') {
    if (!(Test-Path -LiteralPath (Join-Path $bin $file))) { throw "Missing $bin/$file. Build Release and save your chain first." }
}
if (Get-Process -Name dsp_test -ErrorAction SilentlyContinue) { throw 'Another DSP test is running.' }

if (!$RunId) {
    $RunId = "$(Get-Date -Format yyyyMMdd-HHmmss)-$PID"
    $dir = Join-Path $root "build/soaks/$RunId"
    New-Item -ItemType Directory -Path $dir | Out-Null
    $argsList = "-NoProfile -File ""$PSCommandPath"" -RunId $RunId -Seconds $Seconds -Interval $Interval"
    $monitor = Start-Process -FilePath "$PSHOME/pwsh.exe" -ArgumentList $argsList -WorkingDirectory $dir -WindowStyle Hidden -PassThru -RedirectStandardOutput "$dir/monitor.log" -RedirectStandardError "$dir/monitor.err"
    Write-Host "Results in $dir"
    for ($i = 0; $i -lt 150; $i++) {
        if ($monitor.HasExited) { break }
        if (Test-Path "$dir/status.txt") {
            Get-Content "$dir/status.txt"
            return
        }
        Start-Sleep -Milliseconds 100
    }
    if ($monitor.HasExited) {
        if (Test-Path "$dir/status.txt") { Get-Content "$dir/status.txt" }
        if ($monitor.ExitCode -eq 0) { return }
        Get-Content "$dir/monitor.err"
    }
    throw "Start unconfirmed. Check status.txt and monitor.err in $dir."
}

# The launcher creates an isolated log directory for the hidden monitor.
if ($RunId -notmatch '^\d{8}-\d{6}-\d+$') { throw 'Invalid run ID.' }
$dir = Join-Path $root "build/soaks/$RunId"
if (Test-Path "$dir/status.txt") { throw 'Choose an empty results directory.' }
$test = $null
$private = $null
$previous = @{}
$clock = [Diagnostics.Stopwatch]::StartNew()
$started = Get-Date -Format o
$result = 'ERROR'
try {
    Add-Type -TypeDefinition @"
using System.Runtime.InteropServices;
public static class SoakPower {
    [DllImport("kernel32.dll")]
    public static extern uint SetThreadExecutionState(uint flags);
}
"@
    # Keep Windows awake while allowing the display to turn off.
    if (![SoakPower]::SetThreadExecutionState(0x80000001u)) { throw 'Could not request system wakefulness.' }
    # Workers resolve snapshots relative to their executable. Never run against live files.
    $private = New-Item -ItemType Directory -Path "$dir/private"
    New-Item -ItemType Directory -Path "$private/PluginState" | Out-Null
    foreach ($file in 'dsp_test.exe','VSTMic.Plugin.exe','VSTMic.json') {
        Copy-Item -LiteralPath "$bin/$file" -Destination $private
    }
    $settings = Get-Content -Raw -LiteralPath "$private/VSTMic.json" | ConvertFrom-Json
    foreach ($stage in $settings.chain) {
        if ($stage.type -ne 'vst3' -or $stage.enabled -eq $false) { continue }
        if ($stage.id -notmatch '^[a-f0-9-]{1,64}$') { throw 'Save the plugin chain before testing.' }
        $file = "$($stage.id).bin"
        if (!(Test-Path -LiteralPath "$bin/PluginState/$file")) { throw 'Missing plugin snapshot. Save your plugin settings first.' }
        Copy-Item -LiteralPath "$bin/PluginState/$file" -Destination "$private/PluginState"
    }
    $test = Start-Process -FilePath "$private/dsp_test.exe" -ArgumentList "--overnight $Seconds" -WorkingDirectory $dir -WindowStyle Hidden -PassThru -RedirectStandardOutput "$dir/audio.log" -RedirectStandardError "$dir/audio.err"
    "RUNNING since $started for $Seconds seconds. Monitor $PID, test $($test.Id)." | Set-Content "$dir/status.txt"
    while (!$test.HasExited) {
        if (Test-Path "$dir/STOP") { $result = 'CANCELLED'; break }
        if ($clock.Elapsed.TotalSeconds -gt $Seconds + 120) { $result = 'TIMEOUT'; break }
        $workers = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($test.Id) AND Name='VSTMic.Plugin.exe'"
        $ids = @($test.Id) + @($workers | Select-Object -ExpandProperty ProcessId)
        foreach ($p in Get-Process -Id $ids -ErrorAction SilentlyContinue) {
            if ($p.HasExited) { continue }
            $now = $clock.Elapsed.TotalSeconds
            $cpu = $p.CPU
            $key = "$($p.Id)-$($p.StartTime.Ticks)"
            $old = $previous[$key]
            $percent = if ($old) { [Math]::Round(100 * ($cpu - $old.cpu) / ($now - $old.time) / [Environment]::ProcessorCount, 3) }
            $previous[$key] = @{time=$now; cpu=$cpu}
            [pscustomobject]@{
                Time = Get-Date -Format o
                Process = $p.ProcessName
                PID = $p.Id
                Started = $p.StartTime
                CpuPercent = $percent
                PrivateMiB = [Math]::Round($p.PrivateMemorySize64 / 1MB, 2)
                Handles = $p.HandleCount
                Threads = $p.Threads.Count
            } | Export-Csv "$dir/resources.csv" -NoTypeInformation -Append
        }
        for ($i = 0; $i -lt $Interval; $i++) {
            if ($test.WaitForExit(1000) -or (Test-Path "$dir/STOP") -or $clock.Elapsed.TotalSeconds -gt $Seconds + 120) { break }
        }
    }
    if ($test.HasExited) {
        $test.WaitForExit()
        $result = if ($test.ExitCode -eq 0) { 'PASS' } else { "FAIL (exit $($test.ExitCode))" }
    }
} finally {
    if ($test -and !$test.HasExited) { $test.Kill($true); $test.WaitForExit() }
    if ($private -and $private.FullName -eq [IO.Path]::GetFullPath((Join-Path $dir 'private'))) {
        Remove-Item -LiteralPath $private.FullName -Recurse -Force -ErrorAction Continue
    }
    if ('SoakPower' -as [type]) { [void][SoakPower]::SetThreadExecutionState(0x80000000u) }
    "$result. Started $started. Finished $(Get-Date -Format o). Requested $Seconds seconds." | Set-Content "$dir/status.txt"
}
if ($result -ne 'PASS') { exit 1 }
