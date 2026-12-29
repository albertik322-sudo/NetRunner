[CmdletBinding()]
param(
    [string]$QtHome = 'D:\Qt',
    [string]$QtVersion = '6.8.3',
    [ValidateSet('Debug','Release','RelWithDebInfo')][string]$Configuration = 'Release',
    [string]$BuildDirectory = '',
    [ValidateRange(1,32)][int]$Jobs = 3,
    [switch]$CoreOnly,
    [switch]$NoTests,
    [switch]$SamsungUi,
    [switch]$FullUi,
    [ValidateRange(1,3)][int]$UiJobs = 3
)
$ErrorActionPreference = 'Stop'
if (($NoTests -or $CoreOnly) -and ($SamsungUi -or $FullUi)) {
    throw 'The on-screen suite requires a GUI build with BUILD_TESTING.'
}
$Qt = Join-Path $QtHome "$QtVersion\mingw_64"
$Compiler = Join-Path $QtHome 'Tools\mingw1310_64\bin'
$CMake = Join-Path $QtHome 'Tools\CMake_64\bin\cmake.exe'
$CTest = Join-Path $QtHome 'Tools\CMake_64\bin\ctest.exe'
$Ninja = Join-Path $QtHome 'Tools\Ninja'
$OriginalPath = $env:Path
$OriginalLogging = $env:QT_FORCE_STDERR_LOGGING
$OriginalComSpec = $env:ComSpec
$env:Path = "$Qt\bin;$Compiler;$Ninja;$OriginalPath"
if (!$BuildDirectory) {
    $suffix = if ($CoreOnly) {'core'} elseif ($NoTests) {'app'} else {'tests'}
    $BuildDirectory = Join-Path $PSScriptRoot "out\$Configuration-$suffix"
}
Push-Location -LiteralPath $PSScriptRoot
try {
    # Ninja embeds ComSpec in its commands. Some launchers provide a mix of
    # forward and backward slashes that cmd.exe parses as command switches.
    if ($OriginalComSpec) { $env:ComSpec = [System.IO.Path]::GetFullPath($OriginalComSpec) }
    $options = @('-S', $PSScriptRoot, '-B', $BuildDirectory, '-G','Ninja',
        "-DCMAKE_CXX_COMPILER=$Compiler\g++.exe", "-DCMAKE_PREFIX_PATH=$Qt",
        "-DCMAKE_BUILD_TYPE=$Configuration", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DNETTRACER_GUI=$(!$CoreOnly)", "-DBUILD_TESTING=$(!$NoTests)")
    & $CMake @options
    if ($LASTEXITCODE) {throw 'CMake configure failed.'}
    & $CMake --build $BuildDirectory --parallel $Jobs
    if ($LASTEXITCODE) {throw 'Build failed.'}
    if (!$NoTests) {
        & $CTest --test-dir $BuildDirectory --parallel ([Math]::Min(3, $Jobs)) --output-on-failure
        if ($LASTEXITCODE) {throw 'Test suite failed.'}
    }
    if ($SamsungUi -or $FullUi) {
        $ui = Join-Path $PSScriptRoot 'tests\parallel_ui.ps1'
        & $ui -BuildDirectory $BuildDirectory -Jobs $UiJobs -Full:$FullUi
    }
} finally {
    $env:Path=$OriginalPath
    $env:ComSpec=$OriginalComSpec
    $env:QT_FORCE_STDERR_LOGGING=$OriginalLogging
    Pop-Location
}
