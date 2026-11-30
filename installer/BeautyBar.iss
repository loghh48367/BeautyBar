#ifndef MyAppVersion
  #define MyAppVersion "0.1.2"
#endif

#ifdef PayloadDir
  #ifnexist PayloadDir + "\ExplorerTAP.dll"
    #error Missing ExplorerTAP.dll in release payload
  #endif
  #ifnexist PayloadDir + "\NativeGlassHost\BeautyBarGlassHost.exe"
    #error Missing BeautyBarGlassHost.exe in release payload
  #endif
#endif

[Setup]
AppId=BeautyBar.loghh48367
AppName=BeautyBar
AppVersion={#MyAppVersion}
AppPublisherURL=https://github.com/loghh48367/BeautyBar
AppSupportURL=https://github.com/loghh48367/BeautyBar/issues
AppUpdatesURL=https://github.com/loghh48367/BeautyBar/releases
DefaultDirName={autopf}\BeautyBar
DefaultGroupName=BeautyBar
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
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
#ifdef PayloadDir
Source: "{#PayloadDir}\BeautyBar.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\ExplorerTAP.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PayloadDir}\ExplorerTAP-COPYING.md"; DestDir: "{app}"
Source: "{#PayloadDir}\NativeGlassHost\*"; DestDir: "{app}\NativeGlassHost"; Flags: ignoreversion recursesubdirs createallsubdirs
#else
Source: "..\BeautyBar.exe"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "..\LICENSE"; DestDir: "{app}"
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"
Source: "..\INSTALL.md"; DestDir: "{app}"

[INI]
Filename: "{app}\BeautyBar.shared.ini"; Section: "Installation"; Key: "Shared"; String: "1"; Check: IsAdminInstallMode

[UninstallDelete]
Type: files; Name: "{app}\BeautyBar.shared.ini"; Check: IsAdminInstallMode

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
