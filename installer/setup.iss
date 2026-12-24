; Built by "build.bat package", which passes Version. Needs Inno Setup 6.
#define App "DesktopKangaroo"
#define Run "Software\Microsoft\Windows\CurrentVersion\Run"
#define Approved "Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"

[Setup]
AppId={#App}
AppName={#App}
AppVersion={#Version}
AppPublisher=SalvaCB-git
AppPublisherURL=https://github.com/SalvaCB-git/{#App}
VersionInfoVersion={#Version}
DefaultDirName={autopf}\{#App}
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
; Windows 11 24H2: the drawer is the desktop of Explorer, and it looks for its windows where that version puts them.
MinVersion=10.0.26100
DisableProgramGroupPage=yes
DisableReadyPage=yes
LicenseFile=..\LICENSE
SetupIconFile=..\src\app.ico
UninstallDisplayIcon={app}\{#App}.exe
WizardStyle=modern
SolidCompression=yes
OutputDir=..\dist
OutputBaseFilename={#App}-{#Version}-setup
; --exit closes the app, with its settings, and shows the icons of the desktop again.
CloseApplications=no

[Languages]
Name: en; MessagesFile: compiler:Default.isl
Name: es; MessagesFile: compiler:Languages\Spanish.isl

[CustomMessages]
en.StillRunning=DesktopKangaroo could not be closed. Close it from its icon and try again.
es.StillRunning=No se ha podido cerrar DesktopKangaroo. Ciérralo desde su icono y vuelve a intentarlo.

[Files]
Source: ..\bin\{#App}.exe; DestDir: {app}; Flags: ignoreversion
Source: ..\bin\{#App}.Drawer.exe; DestDir: {app}; Flags: ignoreversion
Source: ..\bin\{#App}.Settings.exe; DestDir: {app}; Flags: ignoreversion
Source: ..\LICENSE; DestDir: {app}; Flags: ignoreversion

[Icons]
Name: {autoprograms}\{#App}; Filename: {app}\{#App}.exe

[Registry]
; An update keeps what the user chose in the settings or in the startup apps of Windows.
Root: HKCU; Subkey: {#Run}; ValueType: string; ValueName: {#App}; ValueData: """{app}\{#App}.exe"""; Check: FirstInstall
Root: HKCU; Subkey: {#Run}; ValueType: none; ValueName: {#App}; Flags: dontcreatekey uninsdeletevalue
Root: HKCU; Subkey: {#Approved}; ValueType: none; ValueName: {#App}; Flags: dontcreatekey uninsdeletevalue
Root: HKCU; Subkey: Software\{#App}; Flags: dontcreatekey uninsdeletekey

[Run]
Filename: {app}\{#App}.exe; Flags: nowait

[UninstallRun]
; Also gives the icons back if the app had died before.
Filename: {app}\{#App}.exe; Parameters: --exit; RunOnceId: Exit

[Code]
function FirstInstall: Boolean;
begin
  Result := not RegKeyExists(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#App}_is1');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Code: Integer;
begin
  if FileExists(ExpandConstant('{app}\{#App}.exe')) then
    if not Exec(ExpandConstant('{app}\{#App}.exe'), '--exit', '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
      Result := CustomMessage('StillRunning');
end;
