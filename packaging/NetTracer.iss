#ifndef Version
#define Version "2.0.0"
#endif
[Setup]
AppId={{57481443-4460-4A25-AE23-741E40889642}
AppName=NetRunner
AppPublisher=raskek
AppVersion={#Version}
AppVerName=NetRunner {#Version}
DefaultDirName={localappdata}\Programs\NetRunner
DefaultGroupName=NetRunner
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
DisableProgramGroupPage=yes
DisableWelcomePage=no
WizardStyle=modern
SetupIconFile=NetTracer.ico
UninstallDisplayIcon={app}\NetRunner.exe
UninstallDisplayName=NetRunner
OutputDir={#Destination}
OutputBaseFilename=NetRunner-{#Version}-Setup-x64
Compression=lzma2/normal
SolidCompression=yes
Uninstallable=not IsPortableUpdate
SetupMutex=Local\NetTracer.Update.57481443
ChangesAssociations=yes
CloseApplications=no
RestartApplications=no
VersionInfoVersion={#Version}.0
VersionInfoProductName=NetRunner
VersionInfoCompany=raskek
VersionInfoDescription=NetRunner Network Simulator

[Languages]
Name: russian; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: desktopicon; Description: "Создать ярлык на рабочем столе"; Flags: unchecked; Check: not IsPortableUpdate
Name: openwith; Description: "Добавить NetRunner в меню «Открыть с помощью» для файлов .ntt"; Check: not IsPortableUpdate

[Files]
Source: "{#Distribution}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; Keep user-created shortcuts working only on upgraded installations.
Source: "{#Distribution}\NetRunner.exe"; DestDir: "{app}"; DestName: "NetTracer.exe"; Check: HasLegacyExe; Flags: ignoreversion

[Icons]
Name: "{group}\NetRunner"; Filename: "{app}\NetRunner.exe"; WorkingDir: "{app}"; Check: not IsPortableUpdate
Name: "{userdesktop}\NetRunner"; Filename: "{app}\NetRunner.exe"; WorkingDir: "{app}"; Check: not IsPortableUpdate; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Classes\.ntt\OpenWithProgids"; ValueType: string; ValueName: "NetTracer.Network.1"; ValueData: ""; Flags: uninsdeletevalue; Tasks: openwith; Check: not IsPortableUpdate
Root: HKCU; Subkey: "Software\Classes\NetTracer.Network.1"; ValueType: string; ValueName: ""; ValueData: "Схема NetRunner"; Flags: uninsdeletekey; Tasks: openwith; Check: not IsPortableUpdate
Root: HKCU; Subkey: "Software\Classes\NetTracer.Network.1\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\NetRunner.exe,0"; Tasks: openwith; Check: not IsPortableUpdate
Root: HKCU; Subkey: "Software\Classes\NetTracer.Network.1\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\NetRunner.exe"" ""%1"""; Tasks: openwith; Check: not IsPortableUpdate

[Run]
Filename: "{app}\NetRunner.exe"; Parameters: "--updated-from={param:NTFROM|}"; WorkingDir: "{app}"; Flags: nowait runasoriginaluser; Check: RestartUpdatedApp

[Code]
function IsUpdate: Boolean;
begin
  Result := ExpandConstant('{param:NTUPGRADE|0}') = '1';
end;

function IsPortableUpdate: Boolean;
begin
  Result := IsUpdate and (ExpandConstant('{param:NTPORTABLE|0}') = '1');
end;

function RestartUpdatedApp: Boolean;
begin
  Result := IsUpdate and (ExpandConstant('{param:NTRESTART|0}') = '1');
end;

function OpenProcess(Access: Cardinal; Inherit: Boolean; PID: Cardinal): THandle;
  external 'OpenProcess@kernel32.dll stdcall';
function WaitForSingleObject(Process: THandle; Milliseconds: Cardinal): Cardinal;
  external 'WaitForSingleObject@kernel32.dll stdcall';
function CloseHandle(Handle: THandle): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';
function TryOpenForWrite(Path: String; Access: Cardinal; Share: Cardinal; Security: LongWord;
  Disposition: Cardinal; Flags: Cardinal; Template: THandle): THandle;
  external 'CreateFileW@kernel32.dll stdcall';

function HasLegacyExe: Boolean;
begin
  Result := FileExists(ExpandConstant('{app}\NetTracer.exe'));
end;

function MatchesVersion(Path, Expected: String): Boolean;
var
  Existing: String;
begin
  Result := GetVersionNumbersString(Path, Existing) and (Existing = Expected + '.0');
end;

function CanReplace(Path: String): Boolean;
var
  Handle: THandle;
begin
  Result := True;
  if not FileExists(Path) then exit;
  Handle := TryOpenForWrite(Path, $40000000, 1, 0, 3, 0, 0);
  Result := Handle <> THandle(-1);
  if Result then CloseHandle(Handle);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Target, FromVersion, Current, Legacy: String;
  PID: Integer;
  Handle: THandle;
begin
  Result := '';
  if not IsUpdate then exit;
  Target := AddBackslash(ExpandConstant('{app}'));
  Current := Target + 'NetRunner.exe';
  Legacy := Target + 'NetTracer.exe';
  FromVersion := ExpandConstant('{param:NTFROM|}');
  if (FromVersion = '') or (not FileExists(Target + 'qt.conf')) or
      (not FileExists(Target + 'nettracer_wire.dll')) or
      ((not FileExists(Current)) and (not HasLegacyExe)) or
      (FileExists(Current) and (not MatchesVersion(Current, FromVersion))) or
      (HasLegacyExe and (not MatchesVersion(Legacy, FromVersion))) then
  begin
    Result := 'Версия или папка NetRunner изменилась. Откройте приложение и повторите проверку.';
    exit;
  end;
  PID := StrToIntDef(ExpandConstant('{param:NTPARENT|0}'), 0);
  if PID > 0 then
  begin
    Handle := OpenProcess($00100000, False, PID);
    if Handle <> 0 then
    begin
      if WaitForSingleObject(Handle, 30000) <> 0 then
        Result := 'NetRunner ещё открыт. Сохраните изменения и закройте приложение.';
      CloseHandle(Handle);
      if Result <> '' then exit;
    end;
  end;
  { Check before writing the first file. Never terminate other copies of the editor. }
  if (not CanReplace(Current)) or (not CanReplace(Legacy)) or
     (not CanReplace(Target + 'nettracer_wire.dll')) then
    Result := 'Папка занята или недоступна для записи. Закройте другие окна NetRunner или NetTracer и повторите попытку.';
end;
