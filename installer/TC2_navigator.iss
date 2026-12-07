; TC2 Navigator installer (Inno Setup 5.6.1 unicode - the last Inno Setup that supports Windows XP)
; Build with make_release.bat (it passes /DAppVer=<version from version.h>)

#ifndef AppVer
  #define AppVer "0.0.0"
#endif

[Setup]
; fixed ID - must never change, otherwise new versions would not upgrade the installed one
AppId={{02FEDD23-3DEA-4886-BD7B-AF7FD55AFA30}
AppName=TC2 Navigator
AppVersion={#AppVer}
AppVerName=TC2 Navigator {#AppVer}
VersionInfoVersion={#AppVer}
VersionInfoDescription=TC2 Navigator setup
DefaultDirName={pf}\TC2 Navigator
DefaultGroupName=TC2 Navigator
DisableProgramGroupPage=yes
; TwinCAT usually runs as administrator, so the navigator has to run as administrator too
PrivilegesRequired=admin
OutputDir=..\release
OutputBaseFilename=TC2_Navigator_Setup_{#AppVer}
SetupIconFile=..\ico\icona32.ico
UninstallDisplayIcon={app}\TC2_navigator.exe
Compression=lzma
SolidCompression=yes
ShowLanguageDialog=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "german";  MessagesFile: "compiler:Languages\German.isl"
Name: "czech";   MessagesFile: "compiler:Languages\Czech.isl"

[CustomMessages]
english.AutoStart=Start TC2 Navigator automatically when Windows starts
german.AutoStart=TC2 Navigator automatisch beim Start von Windows starten
czech.AutoStart=Spustit TC2 Navigator automaticky při startu Windows
english.LaunchNow=Start TC2 Navigator now
german.LaunchNow=TC2 Navigator jetzt starten
czech.LaunchNow=Spustit TC2 Navigator nyní

[Icons]
Name: "{group}\TC2 Navigator"; Filename: "{app}\TC2_navigator.exe"
Name: "{group}\User Guide (English)"; Filename: "{app}\docs\TC2 Navigator - User Guide.pdf"
Name: "{group}\Návod k použití (česky)"; Filename: "{app}\docs\TC2 Navigator - Návod k použití.pdf"
Name: "{group}\{cm:UninstallProgram,TC2 Navigator}"; Filename: "{uninstallexe}"

[Tasks]
Name: "autostart"; Description: "{cm:AutoStart}"

[Files]
Source: "..\TC2_navigator32.exe"; DestDir: "{app}"; DestName: "TC2_navigator.exe"; Flags: ignoreversion
Source: "..\docs\*.txt"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "..\docs\*.pdf"; DestDir: "{app}\docs"; Flags: ignoreversion

[Registry]
; Windows XP has no UAC, a plain Run entry is enough there (Vista and newer use a scheduled task, see [Code])
Root: HKLM; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "TC2 Navigator"; ValueData: """{app}\TC2_navigator.exe"""; Flags: uninsdeletevalue; Tasks: autostart; Check: not IsVistaOrNewer

[UninstallDelete]
Type: files; Name: "{app}\TC2_navigator.log"
Type: files; Name: "{app}\TC2_navigator.ini"

[Run]
Filename: "{app}\TC2_navigator.exe"; Description: "{cm:LaunchNow}"; Flags: nowait postinstall skipifsilent runascurrentuser

[Code]
function IsVistaOrNewer: Boolean;
begin
  Result := GetWindowsVersion >= $06000000;
end;

procedure StopNavigator;
var
  rc: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM TC2_navigator.exe', '', SW_HIDE, ewWaitUntilTerminated, rc);
end;

procedure DeleteTask;
var
  rc: Integer;
begin
  Exec(ExpandConstant('{sys}\schtasks.exe'), '/Delete /F /TN "TC2 Navigator"', '', SW_HIDE, ewWaitUntilTerminated, rc);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopNavigator;
  Result := '';
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  rc: Integer;
begin
  if (CurStep = ssPostInstall) and IsVistaOrNewer then
  begin
    DeleteTask;
    { logon task with the highest privileges: starts the navigator elevated without a UAC prompt }
    if IsTaskSelected('autostart') then
      Exec(ExpandConstant('{sys}\schtasks.exe'),
        '/Create /F /TN "TC2 Navigator" /SC ONLOGON /RL HIGHEST /TR "\"' + ExpandConstant('{app}') + '\TC2_navigator.exe\""',
        '', SW_HIDE, ewWaitUntilTerminated, rc);
  end;
end;

function InitializeUninstall: Boolean;
begin
  StopNavigator;
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if (CurUninstallStep = usUninstall) and IsVistaOrNewer then
    DeleteTask;
end;
