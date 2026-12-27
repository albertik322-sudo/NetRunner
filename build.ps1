[CmdletBinding()]
param(
    [string]$QtHome = 'D:\Qt',
    [string]$QtVersion = '6.8.3',
    [ValidateSet('Debug','Release','RelWithDebInfo')][string]$Configuration = 'Release',
    [string]$BuildDirectory = '',
    [ValidateRange(1,32)][int]$Jobs = 3,
    [switch]$CoreOnly,
    [switch]$NoTests,
    [switch]$SamsungUi
)
$ErrorActionPreference = 'Stop'
if ($NoTests -and $SamsungUi) {throw 'The on-screen suite requires BUILD_TESTING.'}
$Qt = Join-Path $QtHome "$QtVersion\mingw_64"
$Compiler = Join-Path $QtHome 'Tools\mingw1310_64\bin'
$CMake = Join-Path $QtHome 'Tools\CMake_64\bin\cmake.exe'
$CTest = Join-Path $QtHome 'Tools\CMake_64\bin\ctest.exe'
$Ninja = Join-Path $QtHome 'Tools\Ninja'
$OriginalPath = $env:Path
$OriginalLogging = $env:QT_FORCE_STDERR_LOGGING
$env:Path = "$Qt\bin;$Compiler;$Ninja;$OriginalPath"
if (!$BuildDirectory) {
    $suffix = if ($CoreOnly) {'core'} elseif ($NoTests) {'app'} else {'tests'}
    $BuildDirectory = Join-Path $PSScriptRoot "out\$Configuration-$suffix"
}
Push-Location -LiteralPath $PSScriptRoot
try {
    $options = @('-S', $PSScriptRoot, '-B', $BuildDirectory, '-G','Ninja',
        "-DCMAKE_CXX_COMPILER=$Compiler\g++.exe", "-DCMAKE_PREFIX_PATH=$Qt",
        "-DCMAKE_BUILD_TYPE=$Configuration", "-DNETTRACER_GUI=$(!$CoreOnly)", "-DBUILD_TESTING=$(!$NoTests)")
    & $CMake @options
    if ($LASTEXITCODE) {throw 'CMake configure failed.'}
    & $CMake --build $BuildDirectory --parallel $Jobs
    if ($LASTEXITCODE) {throw 'Build failed.'}
    if (!$NoTests) {
        & $CTest --test-dir $BuildDirectory --output-on-failure
        if ($LASTEXITCODE) {throw 'Test suite failed.'}
    }
    if ($SamsungUi -and !$CoreOnly) {
        $env:QT_FORCE_STDERR_LOGGING = '1'
        $absolute = (Resolve-Path -LiteralPath $BuildDirectory).Path
        foreach ($size in @('1500 870','1050 660')) {
            $log = Join-Path $absolute ('ui-' + $size.Replace(' ','x') + '.log')
            $proc = Start-Process -FilePath (Join-Path $absolute 'nettracer.exe') -ArgumentList "--samsung --test-ui --size $size" -PassThru -WindowStyle Hidden -RedirectStandardError $log
            if (!$proc.WaitForExit(60000)) {$proc.Kill();throw 'UI suite timeout.'}
            Get-Content -LiteralPath $log
            if ($proc.ExitCode -ne 0) {throw "UI tests failed ($($proc.ExitCode)). Check the secondary Samsung S24E391."}
        }
    }
} finally {
    $env:Path=$OriginalPath
    $env:QT_FORCE_STDERR_LOGGING=$OriginalLogging
    Pop-Location
}
