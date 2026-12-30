[CmdletBinding()]
param(
    [string]$QtHome = 'D:\Qt',
    [string]$QtVersion = '6.8.3',
    [string]$InnoCompiler = '',
    [ValidateRange(1,32)][int]$Jobs = 3,
    [switch]$SkipTests,
    [switch]$SkipBuild,
    [switch]$PortableOnly
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$Qt = Join-Path $QtHome "$QtVersion\mingw_64"
$Compiler = Join-Path $QtHome 'Tools\mingw1310_64\bin'
$dist = Join-Path $root 'dist'
$app = Join-Path $dist 'NetRunner'
$bin = Join-Path $root 'out\Release-app\nettracer.exe'
$oldPath = $env:Path
Push-Location -LiteralPath $root
try {
    if (!$SkipTests) {& "$root\build.ps1" -QtHome $QtHome -QtVersion $QtVersion -Jobs $Jobs}
    if (!$SkipBuild) {& "$root\build.ps1" -QtHome $QtHome -QtVersion $QtVersion -Jobs $Jobs -NoTests}
    $guard = Join-Path $root 'tools\updates\release_guard.py'
    & python -X utf8 $guard --build $bin
    if ($LASTEXITCODE) {throw 'Production build check failed.'}
    $version = (Get-Item -LiteralPath $bin).VersionInfo.ProductVersion
    if ($version -notmatch '^\d+\.\d+\.\d+$') {throw 'Expected a semantic version in the application.'}
    $env:Path="$Qt\bin;$Compiler;$oldPath"
    New-Item -ItemType Directory -Force -Path $app | Out-Null
    $exe = Join-Path $app 'NetRunner.exe'
    Copy-Item -LiteralPath $bin -Destination $exe -Force
    Copy-Item -LiteralPath (Join-Path (Split-Path $bin) 'nettracer_wire.dll') -Destination $app -Force
    & "$Qt\bin\windeployqt.exe" --release --qmldir "$root\src\ui\qml" --no-translations --compiler-runtime --no-opengl-sw --no-system-dxc-compiler --no-ffmpeg --exclude-plugins qopensslbackend --verbose 0 $exe
    if ($LASTEXITCODE) {throw 'windeployqt failed.'}
    foreach ($dll in @('libstdc++-6.dll','libgcc_s_seh-1.dll','libwinpthread-1.dll')) {
        Copy-Item -LiteralPath (Join-Path $Compiler $dll) -Destination $app -Force
    }
    New-Item -ItemType Directory -Force -Path "$app\translations" | Out-Null
    foreach ($qm in @('qtbase_ru.qm','qtdeclarative_ru.qm')) {
        Copy-Item -LiteralPath (Join-Path $Qt "translations\$qm") -Destination "$app\translations" -Force
    }
    Copy-Item -LiteralPath "$root\LICENSES" -Destination $app -Recurse -Force
    foreach ($doc in @('README.md','CHANGELOG.md')) {
        Copy-Item -LiteralPath "$root\$doc" -Destination $app -Force
    }
    $guides = Join-Path $app 'docs'
    New-Item -ItemType Directory -Force -Path "$guides\images" | Out-Null
    foreach ($doc in @('START','GUIDE','CABLES','ENGINE','COURSE','COVERAGE','RADIO','WAVES','MEASUREMENTS','RADIO-MEASUREMENTS','THIRD_PARTY','BUILD','VALIDATION')) {
        Copy-Item -LiteralPath "$root\docs\$doc.md" -Destination $guides -Force
    }
    foreach ($example in @('network.png','example.png','cable.png','netcat.gif','wifi.png')) {
        Copy-Item -LiteralPath "$root\docs\images\$example" -Destination "$guides\images" -Force
    }
    if (Test-Path -LiteralPath "$root\examples") {Copy-Item -LiteralPath "$root\examples" -Destination $app -Recurse -Force}
    @('[Paths]','Prefix=.','Plugins=.','QmlImports=qml','Translations=translations') | Set-Content -LiteralPath "$app\qt.conf" -Encoding ASCII
    & python -X utf8 $guard --app $app
    if ($LASTEXITCODE) {throw 'Distribution contains test code or unexpected files.'}
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $portable = Join-Path $dist "NetRunner-$version-Portable-x64.zip"
    $temp = Join-Path $dist ("portable-"+[Guid]::NewGuid().ToString('N')+".zip")
    [IO.Compression.ZipFile]::CreateFromDirectory($app,$temp,[IO.Compression.CompressionLevel]::Optimal,$true)
    Move-Item -LiteralPath $temp -Destination $portable -Force
    $files = @($portable)
    if (!$PortableOnly) {
        if (!$InnoCompiler) {
            $inno = Join-Path $root 'out\InnoSetup-6.4.3'
            $InnoCompiler = Join-Path $inno 'tools\ISCC.exe'
            if (!(Test-Path -LiteralPath $InnoCompiler)) {
                $package = Join-Path $root 'out\Tools.InnoSetup.6.4.3.nupkg'
                if (!(Test-Path -LiteralPath $package)) {
                    Invoke-WebRequest -UseBasicParsing -Uri 'https://api.nuget.org/v3-flatcontainer/tools.innosetup/6.4.3/tools.innosetup.6.4.3.nupkg' -OutFile $package
                }
                if ((Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash -ne '9d67a2b1155ca5bc825475ceb907aa357c5feb42e474cfd5347eddeef5ad92a5') {throw 'Unexpected Inno Setup package checksum.'}
                [IO.Compression.ZipFile]::ExtractToDirectory($package,$inno)
            }
        }
        $InnoCompiler = (Resolve-Path -LiteralPath $InnoCompiler).Path
        & $InnoCompiler '/Qp' "/DVersion=$version" "/DDestination=$dist" "/DDistribution=$app" "$root\packaging\NetTracer.iss"
        if ($LASTEXITCODE) {throw 'Installer compilation failed.'}
        $files += Join-Path $dist "NetRunner-$version-Setup-x64.exe"
    }
    $files | ForEach-Object {
        (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLowerInvariant()+'  '+[IO.Path]::GetFileName($_)
    } | Set-Content -LiteralPath "$dist\SHA256SUMS.txt" -Encoding ASCII
    Get-Item -LiteralPath $files | Select-Object Name,Length
} finally {
    $env:Path=$oldPath
    Pop-Location
}
