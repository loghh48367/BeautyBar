#ifndef MyAppVersion
  #define MyAppVersion "0.1.0"
#endif

[Setup]
AppId=BeautyBar.loghh48367
AppName=BeautyBar
AppVersion={#MyAppVersion}
AppPublisherURL=https://github.com/loghh48367/BeautyBar
AppSupportURL=https://github.com/loghh48367/BeautyBar/issues
AppUpdatesURL=https://github.com/loghh48367/BeautyBar/releases
DefaultDirName={localappdata}\Programs\BeautyBar
DefaultGroupName=BeautyBar
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
AppMutex=Local\BeautyBar_SingleInstance
CloseApplications=no
RestartApplications=no
SetupIconFile=..\assets\BeautyBar.ico
UninstallDisplayIcon={app}\BeautyBar.exe
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=BeautyBar-{#MyAppVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes

[Files]
Source: "..\BeautyBar.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"
Source: "..\INSTALL.md"; DestDir: "{app}"

[Tasks]
Name: desktopicon; Description: "Create a desktop shortcut"; GroupDescription: "Additional shortcuts:"; Flags: unchecked

[Icons]
Name: "{autoprograms}\BeautyBar"; Filename: "{app}\BeautyBar.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\BeautyBar"; Filename: "{app}\BeautyBar.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\BeautyBar.exe"; Description: "Launch BeautyBar"; Flags: nowait postinstall skipifsilent unchecked

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  RunKey, InstalledExe, RunValue: String;
begin
  if CurUninstallStep <> usUninstall then
    Exit;

  RunKey := 'Software\Microsoft\Windows\CurrentVersion\Run';
  InstalledExe := ExpandConstant('{app}\BeautyBar.exe');
  if RegQueryStringValue(HKCU, RunKey, 'BeautyBar', RunValue) then
    if (CompareText(RunValue, '"' + InstalledExe + '"') = 0) or
       (CompareText(RunValue, InstalledExe) = 0) then
      RegDeleteValue(HKCU, RunKey, 'BeautyBar');
end;
