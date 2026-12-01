param(
    [string]$Exe = 'build\msvc-bench\apps\sandbox\sandbox.exe',
    [int]$Objects = 100000,
    [int]$Frames = 1200,
    [int]$Warmup = 120,
    [int]$Runs = 3,
    [string]$Present = 'immediate',
    [int]$MaxWorkers = 0,
    [int]$TimeoutSeconds = 120,
    [switch]$SkipWorkerSweep
)

# 1-D3 설정 비교. sandbox --benchmark가 스스로 종료하므로 창을 닫을 필요가 없다.
# 각 설정을 $Runs회 실행하고 중앙값과 편차((최댓값-최솟값)/중앙값)를 낸다.
#
#   worker 수 1..N 스윕        (culling on, profiler on)
#   culling off / on 비교      (workers auto, profiler on)
#   profiler off / on 비교     (workers auto, culling on)

if ($MaxWorkers -le 0) {
    $MaxWorkers = [Environment]::ProcessorCount
}

$exePath = (Resolve-Path $Exe).Path
$logDir = Join-Path (Split-Path $exePath) 'logs'

function Get-Median([double[]]$values) {
    if ($values.Count -eq 0) { return 0.0 }
    $sorted = @($values | Sort-Object)
    $middle = [int][math]::Floor($sorted.Count / 2)
    if (($sorted.Count % 2) -eq 1) { return [double]$sorted[$middle] }
    return ([double]$sorted[$middle - 1] + [double]$sorted[$middle]) / 2.0
}

function Get-Spread([double[]]$values) {
    if ($values.Count -lt 2) { return 0.0 }
    $median = Get-Median $values
    if ($median -le 0.0) { return 0.0 }
    $maximum = ($values | Measure-Object -Maximum).Maximum
    $minimum = ($values | Measure-Object -Minimum).Minimum
    return (($maximum - $minimum) / $median) * 100.0
}

function Invoke-Run {
    param(
        [int]$Workers,
        [string]$Culling,
        [string]$Profiler
    )

    $arguments = @('--benchmark', '--objects', "$Objects", '--frames', "$Frames", '--warmup', "$Warmup",
                   '--culling', $Culling, '--profiler', $Profiler, '--present', $Present)
    if ($Workers -gt 0) {
        $arguments += @('--workers', "$Workers")
    }

    $started = Get-Date
    $process = Start-Process -FilePath $exePath -ArgumentList $arguments -PassThru
    if (-not $process.WaitForExit($TimeoutSeconds * 1000)) {
        $process.Kill()
        $process.WaitForExit()
        Write-Warning ("timeout after {0}s: workers={1} culling={2} profiler={3}" -f `
            $TimeoutSeconds, $Workers, $Culling, $Profiler)
        return $null
    }
    if ($process.ExitCode -ne 0) {
        Write-Warning ("exit code {0}: workers={1} culling={2} profiler={3}" -f `
            $process.ExitCode, $Workers, $Culling, $Profiler)
        return $null
    }

    if (-not (Test-Path $logDir)) {
        Write-Warning "log directory not found: $logDir"
        return $null
    }

    $log = Get-ChildItem -Path $logDir -Filter '*.log' |
        Where-Object { $_.LastWriteTime -ge $started.AddSeconds(-1) } |
        Sort-Object LastWriteTime | Select-Object -Last 1
    if (-not $log) {
        Write-Warning ("no log: workers={0} culling={1} profiler={2}" -f $Workers, $Culling, $Profiler)
        return $null
    }

    $headerPattern = 'benchmark: settings objects=(\d+) frames=(\d+) warmup=(\d+) workers=(\d+) ' +
                     'culling=(\w+) profiler=(\w+) present=([\w-]+) build=(\S+)'
    $resultPattern = 'benchmark: result status=(\S+) frames=(\d+) warmup=(\d+) wall=([\d.]+)s fps=([\d.]+) ' +
                     'fps\*=([\d.]+) throughput=([\d.]+)M/s draws=(\d+) profiler=(\w+)'
    $timePattern = 'benchmark: cpu p50=([\d.]+) p95=([\d.]+)ms gpu(~?) p50=([\d.]+) p95=([\d.]+)ms ' +
                   'fence p50=([\d.]+) p95=([\d.]+)ms'
    $segmentPattern = '(\w+) p50=([\d.]+) p95=([\d.]+)ms'

    $sample = $null
    foreach ($line in Get-Content $log.FullName) {
        $header = [regex]::Match($line, $headerPattern)
        if ($header.Success) {
            $sample = [pscustomobject]@{
                Workers  = [int]$header.Groups[4].Value
                Culling  = $header.Groups[5].Value
                Profiler = $header.Groups[6].Value
                Present  = $header.Groups[7].Value
                Build    = $header.Groups[8].Value
                Status   = ''
                Frames   = 0.0
                Wall     = 0.0
                Fps      = 0.0
                FpsUpper = 0.0
                Throughput = 0.0
                Draws    = 0.0
                CpuP50   = 0.0
                CpuP95   = 0.0
                GpuP50   = 0.0
                GpuP95   = 0.0
                FenceP50 = 0.0
                FenceP95 = 0.0
                CullP50  = 0.0
                CullP95  = 0.0
                RecordP50 = 0.0
                RecordP95 = 0.0
                SubmitP50 = 0.0
                SubmitP95 = 0.0
            }
            continue
        }

        if ($null -eq $sample) { continue }

        $result = [regex]::Match($line, $resultPattern)
        if ($result.Success) {
            $sample.Status = $result.Groups[1].Value
            $sample.Frames = [double]$result.Groups[2].Value
            $sample.Wall = [double]$result.Groups[4].Value
            $sample.Fps = [double]$result.Groups[5].Value
            $sample.FpsUpper = [double]$result.Groups[6].Value
            $sample.Throughput = [double]$result.Groups[7].Value
            $sample.Draws = [double]$result.Groups[8].Value
            continue
        }

        $timing = [regex]::Match($line, $timePattern)
        if ($timing.Success) {
            $sample.CpuP50 = [double]$timing.Groups[1].Value
            $sample.CpuP95 = [double]$timing.Groups[2].Value
            $sample.GpuP50 = [double]$timing.Groups[4].Value
            $sample.GpuP95 = [double]$timing.Groups[5].Value
            $sample.FenceP50 = [double]$timing.Groups[6].Value
            $sample.FenceP95 = [double]$timing.Groups[7].Value
            continue
        }

        if ($line -match 'benchmark: segments ') {
            foreach ($segment in [regex]::Matches($line, $segmentPattern)) {
                $name = $segment.Groups[1].Value
                $median = [double]$segment.Groups[2].Value
                $p95 = [double]$segment.Groups[3].Value
                if ($name -eq 'cull') {
                    $sample.CullP50 = $median
                    $sample.CullP95 = $p95
                } elseif ($name -eq 'record') {
                    $sample.RecordP50 = $median
                    $sample.RecordP95 = $p95
                } elseif ($name -eq 'submit') {
                    $sample.SubmitP50 = $median
                    $sample.SubmitP95 = $p95
                }
            }
        }
    }

    if ($null -eq $sample) {
        Write-Warning ("no benchmark lines: workers={0} culling={1} profiler={2}" -f `
            $Workers, $Culling, $Profiler)
        return $null
    }

    if ($sample.Status -ne 'ok') {
        Write-Warning ("status={0}: workers={1} culling={2} profiler={3}" -f `
            $sample.Status, $Workers, $Culling, $Profiler)
        return $null
    }
    if ($sample.Culling -ne $Culling -or $sample.Profiler -ne $Profiler) {
        Write-Warning ("header mismatch: culling={0} profiler={1}" -f $sample.Culling, $sample.Profiler)
    }

    return $sample
}

function Measure-Setting {
    param(
        [string]$Label,
        [int]$Workers,
        [string]$Culling,
        [string]$Profiler
    )

    $samples = @()
    for ($run = 1; $run -le $Runs; ++$run) {
        $sample = Invoke-Run -Workers $Workers -Culling $Culling -Profiler $Profiler
        if ($null -eq $sample) { continue }
        $samples += $sample
        Write-Host ("  {0} run {1}: cpu p50={2:N3} p95={3:N3} gpu p50={4:N3} fps={5:N1} draws={6}" -f `
            $Label, $run, $sample.CpuP50, $sample.CpuP95, $sample.GpuP50, $sample.Fps, $sample.Draws)
    }

    if ($samples.Count -eq 0) { return $null }

    $cpuP50 = [double[]]($samples | ForEach-Object { $_.CpuP50 })
    $cpuP95 = [double[]]($samples | ForEach-Object { $_.CpuP95 })
    $gpuP50 = [double[]]($samples | ForEach-Object { $_.GpuP50 })
    $gpuP95 = [double[]]($samples | ForEach-Object { $_.GpuP95 })
    $fenceP50 = [double[]]($samples | ForEach-Object { $_.FenceP50 })
    $fps = [double[]]($samples | ForEach-Object { $_.Fps })
    $fpsUpper = [double[]]($samples | ForEach-Object { $_.FpsUpper })
    $throughput = [double[]]($samples | ForEach-Object { $_.Throughput })
    $draws = [double[]]($samples | ForEach-Object { $_.Draws })
    $cullP50 = [double[]]($samples | ForEach-Object { $_.CullP50 })
    $recordP50 = [double[]]($samples | ForEach-Object { $_.RecordP50 })
    $submitP50 = [double[]]($samples | ForEach-Object { $_.SubmitP50 })

    return [pscustomobject]@{
        Label      = $Label
        Workers    = $samples[0].Workers
        Culling    = $Culling
        Profiler   = $Profiler
        Runs       = $samples.Count
        Draws      = [int](Get-Median $draws)
        CpuP50     = [math]::Round((Get-Median $cpuP50), 3)
        CpuP50Var  = [math]::Round((Get-Spread $cpuP50), 1)
        CpuP95     = [math]::Round((Get-Median $cpuP95), 3)
        CpuP95Var  = [math]::Round((Get-Spread $cpuP95), 1)
        GpuP50     = [math]::Round((Get-Median $gpuP50), 3)
        GpuP95     = [math]::Round((Get-Median $gpuP95), 3)
        FenceP50   = [math]::Round((Get-Median $fenceP50), 3)
        Fps        = [math]::Round((Get-Median $fps), 1)
        FpsUpper   = [math]::Round((Get-Median $fpsUpper), 1)
        Throughput = [math]::Round((Get-Median $throughput), 2)
        CullP50    = [math]::Round((Get-Median $cullP50), 3)
        RecordP50  = [math]::Round((Get-Median $recordP50), 3)
        SubmitP50  = [math]::Round((Get-Median $submitP50), 3)
    }
}

Write-Output ("present={0} objects={1} frames={2} warmup={3} runs={4} workers=1..{5}" -f `
    $Present, $Objects, $Frames, $Warmup, $Runs, $MaxWorkers)

$results = @()

Write-Output ''
Write-Output '== worker sweep (culling=on, profiler=on) =='
if (-not $SkipWorkerSweep) {
    for ($workers = 1; $workers -le $MaxWorkers; ++$workers) {
        $result = Measure-Setting -Label ("workers=" + $workers) -Workers $workers -Culling 'on' -Profiler 'on'
        if ($null -ne $result) { $results += $result }
    }
}

Write-Output ''
Write-Output '== culling (workers=auto, profiler=on) =='
foreach ($culling in @('off', 'on')) {
    $result = Measure-Setting -Label ("culling=" + $culling) -Workers 0 -Culling $culling -Profiler 'on'
    if ($null -ne $result) { $results += $result }
}

Write-Output ''
Write-Output '== profiler (workers=auto, culling=on) =='
foreach ($profiler in @('off', 'on')) {
    $result = Measure-Setting -Label ("profiler=" + $profiler) -Workers 0 -Culling 'on' -Profiler $profiler
    if ($null -ne $result) { $results += $result }
}

Write-Output ''
Write-Output '== summary =='
$results | Format-Table -AutoSize

Write-Output ''
Write-Output '== markdown =='
'| setting | workers | culling | profiler | runs | draws | cpu p50 | cpu p50 spread | cpu p95 | cpu p95 spread | gpu p50 | gpu p95 | fence p50 | fps | fps* | throughput | cull p50 | record p50 | submit p50 |'
'|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|'
foreach ($row in $results) {
    '| {0} | {1} | {2} | {3} | {4} | {5} | {6:N3} | {7:N1}% | {8:N3} | {9:N1}% | {10:N3} | {11:N3} | {12:N3} | {13:N1} | {14:N1} | {15:N2}M/s | {16:N3} | {17:N3} | {18:N3} |' -f `
        $row.Label, $row.Workers, $row.Culling, $row.Profiler, $row.Runs, $row.Draws,
        $row.CpuP50, $row.CpuP50Var, $row.CpuP95, $row.CpuP95Var, $row.GpuP50, $row.GpuP95,
        $row.FenceP50, $row.Fps, $row.FpsUpper, $row.Throughput, $row.CullP50, $row.RecordP50, $row.SubmitP50
}

$off = @($results | Where-Object { $_.Label -eq 'profiler=off' })
$on = @($results | Where-Object { $_.Label -eq 'profiler=on' })
if (($off.Count -gt 0) -and ($on.Count -gt 0)) {
    $offP50 = $off[0].CpuP50
    $onP50 = $on[0].CpuP50
    $offP95 = $off[0].CpuP95
    $onP95 = $on[0].CpuP95
    Write-Output ''
    if ($offP50 -gt 0.0) {
        Write-Output ("profiler overhead: cpu p50 {0:N3} -> {1:N3} ms ({2:+0.0;-0.0;0.0}%)" -f `
            $offP50, $onP50, (($onP50 - $offP50) / $offP50 * 100.0))
    }
    if ($offP95 -gt 0.0) {
        Write-Output ("profiler overhead: cpu p95 {0:N3} -> {1:N3} ms ({2:+0.0;-0.0;0.0}%)" -f `
            $offP95, $onP95, (($onP95 - $offP95) / $offP95 * 100.0))
    }
}
