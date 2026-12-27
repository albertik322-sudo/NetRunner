# Smoke-test a complete in-place upgrade in a new, unregistered portable copy.
# Run from the repository root after verifying the newly built installer.
param(
 [Parameter(Mandatory=$true)][string]$SourcePackage,
 [Parameter(Mandatory=$true)][string]$ExpectedFolder,
 [Parameter(Mandatory=$true)][string]$FromFolder,
 [string]$FromVersion=''
)
$ErrorActionPreference='Stop'
$root=(Get-Location).Path
$work=Join-Path $root ('.work\portable-check-'+[guid]::NewGuid().ToString('N'))
$box=Join-Path $work 'Копия NetTracer'
$source=(Resolve-Path -LiteralPath $SourcePackage).Path
$expected=(Resolve-Path -LiteralPath $ExpectedFolder).Path
$copy=(Resolve-Path -LiteralPath $FromFolder).Path
$null=New-Item $work -ItemType Directory
$null=New-Item $box -ItemType Directory
$fromExe=if(Test-Path -LiteralPath "$copy\NetRunner.exe"){'NetRunner.exe'}else{'NetTracer.exe'}
$legacy=Test-Path -LiteralPath "$copy\NetTracer.exe"
if(!(Test-Path -LiteralPath "$copy\$fromExe") -or !(Test-Path -LiteralPath "$expected\NetRunner.exe")){throw 'Wrong source'}
$original = (Get-Item -LiteralPath "$copy\$fromExe").VersionInfo.ProductVersion
if (!$FromVersion) {$FromVersion = $original}
if ($FromVersion -ne $original -or $FromVersion -notmatch '^\d+\.\d+\.\d+$') {throw 'Expected an earlier NetTracer package'}
$targetVersion = (Get-Item -LiteralPath "$expected\NetRunner.exe").VersionInfo.ProductVersion
if ([version]$targetVersion -le [version]$original) {throw 'Expected a newer build'}
if ((Get-ChildItem -LiteralPath $copy -Recurse -Attributes ReparsePoint -Force)) {throw 'Use an unpacked release without links'}
foreach ($entry in Get-ChildItem -LiteralPath $copy -Force) {
    Copy-Item -LiteralPath $entry.FullName -Destination $box -Recurse
}
Write-Output "From $original to $targetVersion"
if (!(Test-Path -LiteralPath "$box\platforms\qwindows.dll")) {throw 'Not a full Windows package'}
"untouched" | Set-Content -LiteralPath "$box\User Note.ntt" -Encoding ASCII
Write-Output "Using $work"
function Get-NetTracerTestRegistration {
    $values=Get-ChildItem 'HKCU:/Software/Microsoft/Windows/CurrentVersion/Uninstall'|Where-Object {$_.PSChildName -eq '{57481443-4460-4A25-AE23-741E40889642}_is1'}
    return @(foreach($r in $values){$r.GetValue('InstallLocation'); $r.GetValue('DisplayVersion'); $r.ValueCount})
}
function Invoke-NetTracerSilentTest([string]$previous,[string]$name){
    $log=Join-Path $work "$name.log"
    $options='/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NOCLOSEAPPLICATIONS /NORESTARTAPPLICATIONS /SP- /NTUPGRADE=1 /NTPORTABLE=1 /NTRESTART=0 /NTPARENT=0 /NTFROM='+$previous+' /DIR="'+$box+'" /LOG="'+$log+'"'
    $child=Start-Process -FilePath $source -ArgumentList $options -WorkingDirectory $work -WindowStyle Hidden -PassThru
    if(!$child.WaitForExit(90000)){throw "Timeout. Check $log"}
    if(!(Test-Path -LiteralPath $log)){throw "Log missing at $log"}
    return $child.ExitCode
}
$before=(Get-NetTracerTestRegistration) -join '|'
$beforeHash=(Get-FileHash -LiteralPath "$box\$fromExe").Hash
$rc=Invoke-NetTracerSilentTest '99.0.0' 'mismatch'
if($rc -eq 0 -or (Get-FileHash -LiteralPath "$box\$fromExe").Hash -ne $beforeHash){throw 'Version mismatch guard failed'}
Write-Output "Version mismatch blocked with exit $rc"
$busy=[System.IO.File]::Open("$box\$fromExe",[System.IO.FileMode]::Open,[System.IO.FileAccess]::Read,[System.IO.FileShare]::Read)
try {
    $rc=Invoke-NetTracerSilentTest $FromVersion 'in-use'
    if($rc -eq 0 -or (Get-FileHash -LiteralPath "$box\$fromExe").Hash -ne $beforeHash){throw 'In-use guard failed'}
    Write-Output "Busy executable blocked with exit $rc"
} finally {
    $busy.Dispose()
}
$rc=Invoke-NetTracerSilentTest $FromVersion 'apply'
if($rc -ne 0){Get-Content "$work\apply.log" -Encoding utf8 -Tail 10;throw "Installer failed with exit $rc"}
if($before -ne ((Get-NetTracerTestRegistration) -join '|')){throw 'Portable update changed registration'}
if((Get-Content -LiteralPath "$box\User Note.ntt") -ne 'untouched'){throw 'Custom file was altered'}
if(Get-ChildItem -LiteralPath $box -Filter 'unins*'){throw 'Unexpected uninstaller'}
$count=0
foreach($file in Get-ChildItem -LiteralPath $expected -Recurse -File){
    $rel=$file.FullName.Substring($expected.Length+1)
    $placed=Join-Path $box $rel
    if(!(Test-Path -LiteralPath $placed) -or ((Get-FileHash -LiteralPath $file.FullName).Hash -ne (Get-FileHash -LiteralPath $placed).Hash)){throw "Incorrect file $rel"}
    ++$count
}
if ($legacy -ne (Test-Path -LiteralPath "$box\NetTracer.exe")){throw 'Wrong legacy executable policy'}
if ($legacy -and (Get-FileHash -LiteralPath "$box\NetTracer.exe").Hash -ne (Get-FileHash -LiteralPath "$box\NetRunner.exe").Hash){throw 'Legacy shortcut would open an outdated build'}
Write-Output "Verified $count installed files. Saved file and uninstall registry unchanged."
Write-Output "Test version $((Get-Item -LiteralPath "$box\NetRunner.exe").VersionInfo.ProductVersion)"
