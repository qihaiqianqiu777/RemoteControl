#ifndef MyAppVersion
  #define MyAppVersion "2.2.0"
#endif
#ifndef StageDir
  #define StageDir "..\dist\RemoteControl-windows-x64"
#endif
#ifndef OutDir
  #define OutDir "..\dist"
#endif

[Setup]
AppId={{8F54B8E2-91D4-4A7C-9D3E-6B9F2E5C7A01}
AppName=RemoteControl
AppVersion={#MyAppVersion}
AppVerName=RemoteControl v{#MyAppVersion}
AppPublisher=RemoteControl
AppPublisherURL=https://github.com/qihaiqianqiu777/RemoteControl
AppSupportURL=https://github.com/qihaiqianqiu777/RemoteControl/issues
AppUpdatesURL=https://github.com/qihaiqianqiu777/RemoteControl/releases
DefaultDirName={code:GetDefaultInstallDir}
DefaultGroupName=RemoteControl
DisableProgramGroupPage=yes
DisableDirPage=no
AllowNoIcons=yes
OutputDir={#OutDir}
OutputBaseFilename=RemoteControl-windows-x64-setup
SetupIconFile=..\assets\app_icon.ico
UninstallDisplayIcon={app}\RemoteQtClient.exe
UninstallDisplayName=RemoteControl v{#MyAppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut (创建桌面快捷方式)"; GroupDescription: "Additional tasks:"; Flags: checkedonce
Name: "autostartserver"; Description: "Start RemoteServer in system tray on Windows login (开机自动启动被控端托盘)"; GroupDescription: "Additional tasks:"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\RemoteControl"; Filename: "{app}\RemoteQtClient.exe"; WorkingDir: "{app}"
Name: "{group}\RemoteControl Host (Tray)"; Filename: "{app}\RemoteServer.exe"; Parameters: "--tray"; WorkingDir: "{app}"
Name: "{group}\Uninstall RemoteControl"; Filename: "{uninstallexe}"
Name: "{autodesktop}\RemoteControl"; Filename: "{app}\RemoteQtClient.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "RemoteControlServer"; ValueData: """{app}\RemoteServer.exe"" --tray"; Flags: uninsdeletevalue; Tasks: autostartserver

[Run]
Filename: "{app}\RemoteQtClient.exe"; Description: "Launch RemoteControl (立即启动 RemoteControl)"; Flags: nowait postinstall skipifsilent

[Code]
const
  DRIVE_FIXED = 3;

function GetDriveTypeW(lpRootPathName: string): Cardinal;
  external 'GetDriveTypeW@kernel32.dll stdcall';

function GetDefaultInstallDir(Param: string): string;
var
  DriveCode: Integer;
  RootPath: string;
begin
  { Automatically pick the first available non-C fixed drive (D:\RemoteControl, E:\RemoteControl, ...) }
  for DriveCode := 68 to 90 do
  begin
    RootPath := Chr(DriveCode) + ':\';
    if GetDriveTypeW(RootPath) = DRIVE_FIXED then
    begin
      Result := Chr(DriveCode) + ':\RemoteControl';
      Exit;
    end;
  end;

  { Fallback only when C: is the sole fixed drive on the machine }
  Result := ExpandConstant('{localappdata}\Programs\RemoteControl');
end;
