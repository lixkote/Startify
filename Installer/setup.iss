; build the solution first

#define MyAppName "Startify"
#define MyAppVersion "0.4.5"
#define MyAppPublisher "Lixkote"
#define MyAppURL "https://github.com/Lixkote/Startify"
#define MyAppExeName "Startify.exe"

; control panel item
#define PanelId "{{5C1B7A52-3E0D-4F0A-9C36-7D1E5B0A41F3}"

[Setup]
; same id as before so it upgrades old installs
AppId={{8E255BB3-864C-4C18-88C6-2C1F6E721C78}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DisableDirPage=yes
MinVersion=10.0.22000
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
LicenseFile=EULA.rtf
OutputDir=Output
OutputBaseFilename=StartifySetup-{#MyAppVersion}
VersionInfoVersion={#MyAppVersion}
SetupIconFile=..\Startify\startify.ico
UninstallDisplayName={#MyAppName}
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=force

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"

[CustomMessages]
english.SettingsName=Startify Settings
polish.SettingsName=Ustawienia Startify
english.PanelTip=Change how the Startify start menu looks and works
polish.PanelTip=Zmień wygląd i działanie menu Start Startify
english.RemoveSettings=Remove your Startify settings and pinned tiles too?
polish.RemoveSettings=Usunąć też ustawienia Startify i przypięte kafelki?

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[InstallDelete]
; 0.3 leftovers
Type: files; Name: "{app}\Shell.exe"
Type: files; Name: "{app}\StartifyBackend.*"
Type: filesandordirs; Name: "{app}\Settings"

[Files]
Source: "..\bin\Startify\*"; DestDir: "{app}"; Excludes: "StartifyHook.dll,StartifyButton.dll,StartifyFlyouts.dll,*.pdb,*.lib,*.exp,*.winmd,*.log"; Flags: ignoreversion recursesubdirs createallsubdirs
; explorer lets go of it when startify quits, but just in case
Source: "..\bin\hook\StartifyHook.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete

Source: "..\bin\button\StartifyButton.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "..\bin\flyouts\StartifyFlyouts.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\Hook\minhook\LICENSE.txt"; DestDir: "{app}"; DestName: "MinHook license.txt"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autoprograms}\{cm:SettingsName}"; Filename: "{app}\{#MyAppExeName}"; Parameters: "--settings"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{#PanelId}"; ValueType: string; ValueData: "{#MyAppName}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{#PanelId}"; ValueType: string; ValueName: "InfoTip"; ValueData: "{cm:PanelTip}"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{#PanelId}"; ValueType: string; ValueName: "System.ApplicationName"; ValueData: "Lixkote.Startify"
; 1 = Appearance and Personalization
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{#PanelId}"; ValueType: string; ValueName: "System.ControlPanel.Category"; ValueData: "1"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{#PanelId}\DefaultIcon"; ValueType: string; ValueData: "{app}\{#MyAppExeName},0"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{#PanelId}\Shell\Open\Command"; ValueType: expandsz; ValueData: """{app}\{#MyAppExeName}"" --settings"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ControlPanel\NameSpace\{#PanelId}"; ValueType: string; ValueData: "{#MyAppName}"; Flags: uninsdeletekey

Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Startify"; ValueData: """{app}\{#MyAppExeName}"" --background"; Flags: uninsdeletevalue

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{localappdata}\Startify"

[Code]
procedure StopStartify;
var
  Code: Integer;
begin
  // ask nicely first so it puts the windows start button back
  if FileExists(ExpandConstant('{app}\{#MyAppExeName}')) then
  begin
    Exec(ExpandConstant('{app}\{#MyAppExeName}'), '--exit', '', SW_HIDE, ewWaitUntilTerminated, Code);
    Sleep(2500);
  end;
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/f /im Startify.exe /im StartifyBackend.exe /im StartifyMain.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopStartify;
  Result := '';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then StopStartify;
  if CurUninstallStep = usPostUninstall then
  begin
    RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Startify');
    if not UninstallSilent and DirExists(ExpandConstant('{%USERPROFILE}\Startify')) then
      if MsgBox(CustomMessage('RemoveSettings'), mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
        DelTree(ExpandConstant('{%USERPROFILE}\Startify'), True, True, True);
  end;
end;
