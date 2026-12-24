#Requires -Version 7.0
<#
.SYNOPSIS
Reproducible baseline performance benchmark for VSTMic.

.DESCRIPTION
Measures:
1. Built-in DSP chain timing (dsp_test.exe --soak in an isolated default-chain folder)
2. Saved chain DSP timing (dsp_test.exe --soak against a copy of saved VSTMic.json, if present)
3. Raw WASAPI virtual-cable round-trip latency (cable_test.exe --latency, when -IncludeCable is set)
4. Live VSTMic process-tree CPU, memory, handles, and threads across supervisor (VSTMic),
   UI (VSTMic.UI), engine (VSTMic.Engine), and plugin workers (VSTMic.Plugin), when -SampleLive is set.
#>
param(
    [ValidateRange(5, 600)][int]$SoakSeconds = 15,
    [ValidateRange(5, 300)][int]$LiveSeconds = 20,
    [ValidateRange(1, 30)][int]$WarmupSeconds = 5,
    [switch]$IncludeCable,
    [switch]$SampleLive,
    [switch]$SkipSoak,
    [string]$BinDir
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$bin = if ($BinDir) { $BinDir } else { Join-Path $root 'build/windows/bin/Release' }

foreach ($exe in 'dsp_test.exe', 'VSTMic.Plugin.exe') {
    if (!(Test-Path -LiteralPath (Join-Path $bin $exe))) {
        throw "Missing $exe in $bin. Build Release first."
    }
}

$os = [System.Environment]::OSVersion.VersionString
$cores = [Environment]::ProcessorCount
$rev = (git -C $root rev-parse --short HEAD 2>$null)
Write-Host "=== VSTMic Performance Benchmark ==="
Write-Host "Date:   $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz')"
Write-Host "Commit: $rev | Cores: $cores | OS: $os"
Write-Host ""

function Run-IsolatedSoak([string]$Label, [string]$ConfigPath) {
    $tmp = Join-Path $env:TEMP "vstmic-bench-$([guid]::NewGuid())"
    New-Item -ItemType Directory -Path $tmp | Out-Null
    try {
        Copy-Item -LiteralPath (Join-Path $bin 'dsp_test.exe') -Destination $tmp
        Copy-Item -LiteralPath (Join-Path $bin 'VSTMic.Plugin.exe') -Destination $tmp
        Copy-Item -LiteralPath $ConfigPath -Destination (Join-Path $tmp 'VSTMic.json')
        Write-Host "--- DSP Soak: $Label (${SoakSeconds}s) ---"
        & (Join-Path $tmp 'dsp_test.exe') --soak $SoakSeconds
        Write-Host "Exit code: $LASTEXITCODE"
        Write-Host ""
    } finally {
        Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
    }
}

if (!$SkipSoak) {
    Run-IsolatedSoak 'Built-in defaults only (HPF + Shelf + Compressor)' (Join-Path $root 'src/config/defaults.json')

    $savedConfig = Join-Path $bin 'VSTMic.json'
    if (Test-Path -LiteralPath $savedConfig) {
        Run-IsolatedSoak 'Saved chain (fresh workers, default plugin state)' $savedConfig
    }
}

if ($IncludeCable) {
    $cableExe = Join-Path $bin 'cable_test.exe'
    if (Test-Path -LiteralPath $cableExe) {
        Write-Host "--- WASAPI Virtual Cable Round-Trip Latency ---"
        & $cableExe --latency
        Write-Host "Exit code: $LASTEXITCODE"
        Write-Host ""
    }
}

if ($SampleLive) {
    Write-Host "--- Live Process-Tree Resource Sample (warmup ${WarmupSeconds}s, sample ${LiveSeconds}s) ---"
    $running = Get-Process -Name 'VSTMic*' -ErrorAction SilentlyContinue
    if (!$running) {
        Write-Warning "No VSTMic processes running. Launch VSTMic.exe first to sample live resources."
    } else {
        Start-Sleep -Seconds $WarmupSeconds
        $prev = @{}
        $samples = @{}
        $clock = [Diagnostics.Stopwatch]::StartNew()
        for ($tick = 0; $tick -le $LiveSeconds; $tick++) {
            $now = $clock.Elapsed.TotalSeconds
            $procs = Get-Process -Name 'VSTMic*' -ErrorAction SilentlyContinue
            $totalCpu = 0.0; $totalPriv = 0.0; $totalWs = 0.0; $totalHandles = 0; $totalThreads = 0
            $haveCpu = $false
            foreach ($p in $procs) {
                if ($p.HasExited) { continue }
                $key = "$($p.ProcessName)#$($p.Id)"
                $cpu = $p.CPU
                $priv = $p.PrivateMemorySize64 / 1MB
                $ws = $p.WorkingSet64 / 1MB
                $handles = $p.HandleCount
                $threads = $p.Threads.Count
                if ($prev.ContainsKey($key)) {
                    $dt = $now - $prev[$key].t
                    $pct = if ($dt -gt 0) { 100.0 * ($cpu - $prev[$key].c) / $dt / $cores } else { 0.0 }
                    if (!$samples.ContainsKey($key)) { $samples[$key] = [System.Collections.Generic.List[object]]::new() }
                    $samples[$key].Add([pscustomobject]@{ Cpu=$pct; Priv=$priv; Ws=$ws; Handles=$handles; Threads=$threads })
                    $totalCpu += $pct; $haveCpu = $true
                }
                $totalPriv += $priv; $totalWs += $ws; $totalHandles += $handles; $totalThreads += $threads
                $prev[$key] = @{ t=$now; c=$cpu }
            }
            if ($haveCpu) {
                if (!$samples.ContainsKey('TOTAL')) { $samples['TOTAL'] = [System.Collections.Generic.List[object]]::new() }
                $samples['TOTAL'].Add([pscustomobject]@{ Cpu=$totalCpu; Priv=$totalPriv; Ws=$totalWs; Handles=$totalHandles; Threads=$totalThreads })
            }
            if ($tick -lt $LiveSeconds) { Start-Sleep -Seconds 1 }
        }

        function Median([double[]]$arr) {
            if (!$arr -or $arr.Count -eq 0) { return 0.0 }
            $s = $arr | Sort-Object
            return $s[[int]($s.Count / 2)]
        }

        $rows = foreach ($k in ($samples.Keys | Where-Object { $_ -ne 'TOTAL' } | Sort-Object) + @('TOTAL')) {
            if (!$samples.ContainsKey($k)) { continue }
            $list = $samples[$k]
            [pscustomobject]@{
                Process       = $k
                Samples       = $list.Count
                CpuMedPct     = [Math]::Round((Median ($list.Cpu)), 3)
                CpuMaxPct     = [Math]::Round((($list.Cpu | Measure-Object -Maximum).Maximum), 3)
                PrivMedMiB    = [Math]::Round((Median ($list.Priv)), 2)
                WsMedMiB      = [Math]::Round((Median ($list.Ws)), 2)
                HandlesEnd    = $list[$list.Count - 1].Handles
                ThreadsEnd    = $list[$list.Count - 1].Threads
            }
        }
        ($rows | Format-Table -AutoSize | Out-String).TrimEnd() | Write-Host
    }
}
