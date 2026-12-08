#define MyAppName "Undulate"
#define MyAppVersion "0.1.0"
#define MyAppPublisher "Undulate"
#define MyAppExeName "UndulateTray.exe"

[Setup]
AppId={{8F64D4A2-7D32-4C19-A923-5E1C7E20B418}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=..\dist
OutputBaseFilename=UndulateSetup-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Files]
Source: "..\dist\Undulate\UndulateAPO.dll"; DestDir: "{app}"; Flags: ignoreversion regserver 64bit
Source: "..\dist\Undulate\UndulateService.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\Undulate\UndulateTray.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\Undulate\assets\*"; DestDir: "{app}\assets"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\dist\Undulate\web\*"; DestDir: "{app}\web"; Flags: ignoreversion recursesubdirs createallsubdirs

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Undulate"; ValueData: """{app}\{#MyAppExeName}"""; Flags: uninsdeletevalue

[Run]
Filename: "icacls.exe"; Parameters: """{app}"" /grant *S-1-5-19:(OI)(CI)(RX) /grant BUILTIN\Users:(OI)(CI)(RX) /grant *S-1-15-2-1:(OI)(CI)(RX) /T /Q"; Flags: runhidden
Filename: "cmd.exe"; Parameters: "/c mkdir ""C:\ProgramData\Undulate"" 2>nul & icacls ""C:\ProgramData\Undulate"" /grant *S-1-5-19:(OI)(CI)(M) /grant ""NT SERVICE\Audiosrv"":(OI)(CI)(M) /grant BUILTIN\Users:(OI)(CI)(M) /Q"; Flags: runhidden
Filename: "{app}\UndulateService.exe"; Parameters: "--hook-all"; Flags: runhidden waituntilterminated
Filename: "{app}\UndulateService.exe"; Parameters: "--install-service"; Flags: runhidden waituntilterminated
Filename: "{app}\{#MyAppExeName}"; Description: "Launch Undulate in system tray"; Flags: nowait postinstall skipifsilent runasoriginaluser

[UninstallRun]
Filename: "taskkill.exe"; Parameters: "/F /IM UndulateTray.exe"; Flags: runhidden; RunOnceId: "KillTray"
Filename: "{app}\UndulateService.exe"; Parameters: "--uninstall-service"; Flags: runhidden waituntilterminated; RunOnceId: "UninstSvc"
Filename: "{app}\UndulateService.exe"; Parameters: "--restore-all"; Flags: runhidden waituntilterminated; RunOnceId: "RestoreFx"
Filename: "net.exe"; Parameters: "stop Audiosrv /y"; Flags: runhidden waituntilterminated; RunOnceId: "StopAudio"
Filename: "regsvr32.exe"; Parameters: "/u /s ""{app}\UndulateAPO.dll"""; Flags: runhidden waituntilterminated; RunOnceId: "UnregApo"
Filename: "net.exe"; Parameters: "start Audiosrv"; Flags: runhidden waituntilterminated; RunOnceId: "StartAudio"
