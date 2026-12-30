# Windows PowerShell 5.1 / PowerShell 7. Only the QA build can select the secondary Samsung.
# .\tests\parallel_ui.ps1 -BuildDirectory out\Release-tests -Jobs 3 -Groups arrival,palette-hover
# -Full exercises the whole matrix. Use -Jobs 1 as a serial baseline.
[CmdletBinding(DefaultParameterSetName='Selected')]
param(
    [string]$BuildDirectory = (Join-Path $PSScriptRoot '..\out\Release-tests'),
    [ValidateRange(1,5)][int]$Jobs = 2,
    [Parameter(ParameterSetName='Selected')][string[]]$Groups = @('default'),
    [Parameter(ParameterSetName='Selected')][string[]]$Sizes = @('1050x660','1500x870'),
    [Parameter(ParameterSetName='Selected')][ValidateRange(80,160)][int]$Percent = 100,
    [Parameter(ParameterSetName='All', Mandatory=$true)][switch]$Full,
    [ValidateRange(1,1800)][int]$TimeoutSec = 220,
    [string]$LogDirectory
)
$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $BuildDirectory).Path
$exe = Join-Path $build 'nettracer.exe'
$cache = @{}
foreach ($line in Get-Content -LiteralPath "$build\CMakeCache.txt" -Encoding UTF8) {
    if ($line -match '^(\w+):\w+=(.*)$') { $cache[$Matches[1]] = $Matches[2] }
}
if ($cache.BUILD_TESTING -notin 'ON','TRUE','1' -or $cache.NETTRACER_GUI -notin 'ON','TRUE','1' -or
    $cache.CMAKE_CACHEFILE_DIR -replace '/','\' -ne $build -or
    $cache.CMAKE_HOME_DIRECTORY -replace '/','\' -ne (Split-Path $PSScriptRoot)) {
    throw 'Expected a GUI test build from this source tree. Do not use a distribution.'
}

# No arbitrary options, external files, live update checks or report delivery.
$allowed = ('quiz school default finals exam learn advanced illustration inter knowledge basics letters ' +
    'arrival palette-hover palette choices pet canvas layouts stars touch draft feedback ' +
    'air room rf station screen cable bgp ospf ipsec gre ipv6 native6 dns apps provider lease ' +
    'tree speed snmp service rescue burst conflict defer report update update-report scale').Split(' ')
$cases = [ordered]@{}
function Add-UiScenario([string]$Group, [string]$Size, [int]$Scale) {
    if ($Group -cnotin $allowed) { throw "Unknown or unsafe UI group: $Group" }
    if ($Size -cnotmatch '^[1-9][0-9]{2,3}x[1-9][0-9]{2,3}$') { throw "Invalid UI size: $Size" }
    $key = "$Group-$Size-$Scale"
    $flag = if ($Group -eq 'layouts') {'--layouts'} elseif ($Group -ne 'default') {"--$Group-check"}
    $cases[$key] = [pscustomobject]@{Name=$key; Group=$Group; Size=$Size.Replace('x',' '); Percent=$Scale; Flag=$flag}
}
if ($Full) {
    foreach ($group in $allowed) { Add-UiScenario $group '1050x660' 100 }
    foreach ($group in 'default school exam learn pet choices advanced air room bgp feedback ipv6 ospf screen station draft cable gre dns speed tree provider lease native6 scale arrival palette-hover canvas'.Split(' ')) {
        Add-UiScenario $group '1550x886' 100
    }
    foreach ($group in 'arrival','palette-hover','room','cable','exam','learn') {
        Add-UiScenario $group '1050x660' 80
        Add-UiScenario $group '1550x886' 125
        Add-UiScenario $group '1700x964' 145
    }
    Add-UiScenario 'station' '1550x886' 125
} else {
    foreach ($group in $Groups -split ',') {
        foreach ($size in $Sizes -split ',') { Add-UiScenario $group $size $Percent }
    }
}
if (!$cases.Count) { throw 'No UI scenarios selected.' }

# The application ignores all QA switches in production. Refuse even a stale
# or replaced binary: a missing scenario flag would silently run the default suite.
$image = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($exe))
$flags = @('--samsung','--screens','--test-ui','--ui-percent') + @($cases.Values.Flag)
foreach ($flag in $flags | Where-Object { $_ } | Sort-Object -Unique) {
    if (!$image.Contains($flag)) { throw "QA executable missing $flag. Rebuild the test target." }
}
$image = $null
if (!$LogDirectory) { $LogDirectory = Join-Path $build 'ui-runs' }
$run = Join-Path $LogDirectory ((Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8))
$run = (New-Item -ItemType Directory -Path $run).FullName
Write-Output ("Samsung UI: {0} scenarios, {1} workers. Logs: {2}" -f $cases.Count,$Jobs,$run)

function Start-UiWorker([string]$Name,[string]$File,[string]$Options) {
    $dir = (New-Item -ItemType Directory -Path (Join-Path $run $Name)).FullName
    # Start-Process copies the environment at launch. No shared temp or QML cache.
    $env:TEMP = $dir
    $env:TMP = $dir
    $env:QML_DISK_CACHE_PATH = Join-Path $dir 'qml-cache'
    $log = Join-Path $dir 'stderr.log'
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $proc = Start-Process -FilePath $File -ArgumentList $Options -WorkingDirectory $dir -WindowStyle Hidden -PassThru -RedirectStandardError $log -RedirectStandardOutput "$dir\stdout.log"
    # Windows PowerShell 5.1 otherwise returns a null ExitCode after redirection.
    $null = $proc.Handle
    return [pscustomobject]@{Name=$Name; Process=$proc; Log=$log; Clock=$clock}
}

function Stop-UiWorker($Worker) {
    $proc = $Worker.Process
    if (!$proc.HasExited) { $proc.Kill() }
    $proc.WaitForExit()
    $proc.Dispose()
}

function Invoke-UiPreparation([string]$Name,[string]$File,[string]$Options) {
    $task = Start-UiWorker $Name $File $Options
    try {
        if (!$task.Process.WaitForExit(1000*$TimeoutSec)) { throw "$Name timeout. See $($task.Log)" }
        $task.Process.WaitForExit()
        if ($task.Process.ExitCode -ne 0) { throw "$Name failed. See $($task.Log)" }
        return [IO.File]::ReadAllText($task.Log)
    } finally { Stop-UiWorker $task }
}

$saved = @{}
foreach ($key in 'Path','TEMP','TMP','QT_FORCE_STDERR_LOGGING','QT_QPA_PLATFORM','QSG_RHI_BACKEND','QML_DISK_CACHE_PATH') {
    $saved[$key] = [Environment]::GetEnvironmentVariable($key)
}
$elapsed = [Diagnostics.Stopwatch]::StartNew()
$running = @{}
$results = @()
try {
    $qt = Join-Path $cache.Qt6_DIR '..\..\..\bin'
    $env:Path = "$qt;$(Split-Path $cache.CMAKE_CXX_COMPILER);$env:Path"
    $env:QT_FORCE_STDERR_LOGGING = '1'
    $env:QT_QPA_PLATFORM = 'windows'
    if ($env:QSG_RHI_BACKEND -eq 'software') { $env:QSG_RHI_BACKEND = $null }

    # The QA executable checks the monitor ID and excludes the primary display
    # before creating windows. Each process repeats that check on startup.
    $screens = Invoke-UiPreparation 'screens' $exe '--samsung --screens'
    if ($screens -notmatch '(?m)^("[^"]+") "[^"]*" QRect\([^\r\n]*\) true\s*$') {
        throw 'Secondary Samsung S24E391 unavailable. No UI cases started.'
    }
    $screen = '(?m)^Screen ' + [regex]::Escape($Matches[1]) + ' DPR '
    if ($cases.Values.Group -contains 'scale') {
        $network = Join-Path $run 'OSPF.ntt'
        $null = Invoke-UiPreparation 'network' "$build\test_scale.exe" ('--large --export "' + $network + '"')
        if (!(Test-Path -LiteralPath $network -PathType Leaf)) { throw 'Synthetic network export failed.' }
    }

    $pending = [Collections.Queue]::new([object[]]$cases.Values)
    while ($pending.Count -or $running.Count) {
        while ($pending.Count -and $running.Count -lt $Jobs) {
            $case = $pending.Dequeue()
            $options = "--samsung --test-ui --size $($case.Size) --ui-percent $($case.Percent) $($case.Flag)"
            if ($case.Group -eq 'scale') { $options += ' "' + $network + '"' }
            $running[$case.Name] = Start-UiWorker $case.Name $exe $options
        }
        foreach ($task in @($running.Values)) {
            $proc = $task.Process
            $timeout = !$proc.HasExited -and $task.Clock.Elapsed.TotalSeconds -ge $TimeoutSec
            if ($timeout) { $proc.Kill() } elseif (!$proc.HasExited) { continue }
            # Flush both redirections, including the final qInfo() line.
            $proc.WaitForExit()
            $code = $proc.ExitCode
            $text = [IO.File]::ReadAllText($task.Log)
            $report = [regex]::Match($text,'(?m)\bchecks (\d+) failed (\d+)\s*$')
            $checks = [int]$report.Groups[1].Value
            $issue = if ($timeout) {'timeout'}
                elseif ($code -ne 0) {"exit $code"}
                elseif ($text -notmatch $screen) {'unexpected display'}
                elseif (!$report.Success -or !$checks -or [int]$report.Groups[2].Value) {'missing or failed checks'}
                elseif ($text -match 'TypeError|ReferenceError|RangeError|FAIL |is not installed|Binding loop|Cannot assign|Unable to assign') {'UI error'}
                else {''}
            $seconds = [math]::Round($task.Clock.Elapsed.TotalSeconds,2)
            $results += [pscustomobject]@{Name=$task.Name; ExitCode=$code; Checks=$checks; Seconds=$seconds; Error=$issue; Log=$task.Log}
            Write-Output ("[{0}/{1}] {2} {3}s, {4} checks {5}" -f $results.Count,$cases.Count,$task.Name,$seconds,$checks,$issue)
            $running.Remove($task.Name)
            $proc.Dispose()
            if ($code -in 3,4,8 -or $issue -eq 'unexpected display') { throw "Display check failed. See $($task.Log)" }
        }
        if ($running.Count -eq $Jobs -or !$pending.Count) { Start-Sleep -Milliseconds 50 }
    }
} finally {
    foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key,$saved[$key]) }
    foreach ($task in @($running.Values)) { Stop-UiWorker $task }
    $failures = @($results | Where-Object { $_.Error })
    $summary = [ordered]@{
        Jobs=$Jobs; Seconds=[math]::Round($elapsed.Elapsed.TotalSeconds,2); Planned=$cases.Count
        Completed=$results.Count; Failed=$failures.Count; Checks=[int]($results | Measure-Object Checks -Sum).Sum
        Results=$results
    }
    $summary | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$run\summary.json" -Encoding UTF8
    Write-Output ("{0}/{1} scenarios completed, {2} failed, {3} checks in {4}s" -f $results.Count,$cases.Count,$failures.Count,$summary.Checks,$summary.Seconds)
}
if ($failures.Count) { throw "UI errors: $($failures.Name -join ', '). See $run\summary.json" }
