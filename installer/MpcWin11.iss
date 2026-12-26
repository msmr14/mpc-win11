; MPC-HC Win11 Inno Setup 6 Installer Script
; Installs self-contained x64 build with per-user default (no forced UAC),
; clean Open With registration, and complete registry rollback on uninstall.

#ifndef MyAppVersion
  #define MyAppVersion "1.1.0"
#endif
#ifndef MyAppArch
  #define MyAppArch "x64"
#endif
#ifndef SourceDir
  #define SourceDir "..\build\x64\Release"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

#define MyAppName "Lightgate Player"
#define MyAppPublisher "msmr14"
#define MyAppURL "https://github.com/msmr14/lightgate-player"
#define MyAppExeName "MpcWin11.exe"

[Setup]
AppId={{8E9B3A1D-6C47-4F22-9C7A-5D1A2B3C4D5E}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}/issues
AppUpdatesURL={#MyAppURL}/releases
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
LicenseFile=..\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=MpcWin11-v{#MyAppVersion}-Setup-{#MyAppArch}
SetupIconFile=..\Assets\app.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
#if MyAppArch == "arm64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
MinVersion=10.0.19041
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "openwith"; Description: "Register MPC-HC Win11 in Windows 'Open With' menu (video & audio)"; GroupDescription: "File Associations:"
Name: "openwith_playlists"; Description: "Also include playlists (.m3u, .m3u8, .pls, .mpcpl)"; GroupDescription: "File Associations:"; Flags: unchecked
Name: "openwith_subs"; Description: "Also include subtitle files (.srt, .ass, .ssa, .vtt, .sub)"; GroupDescription: "File Associations:"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "portable.flag,*.pdb,*.lib,*.exp,*.ilk,*.iobj,*.ipdb,*.pyc,__pycache__\*,logs\*,settings.json,positions.json"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\CODE_SIGNING_POLICY.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\scripts\register-open-with.ps1"" -ExePath ""{app}\{#MyAppExeName}"""; Tasks: openwith and not openwith_playlists and not openwith_subs; Flags: runhidden waituntilterminated
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\scripts\register-open-with.ps1"" -ExePath ""{app}\{#MyAppExeName}"" -IncludePlaylists"; Tasks: openwith and openwith_playlists and not openwith_subs; Flags: runhidden waituntilterminated
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\scripts\register-open-with.ps1"" -ExePath ""{app}\{#MyAppExeName}"" -IncludeSubtitles"; Tasks: openwith and not openwith_playlists and openwith_subs; Flags: runhidden waituntilterminated
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\scripts\register-open-with.ps1"" -ExePath ""{app}\{#MyAppExeName}"" -IncludePlaylists -IncludeSubtitles"; Tasks: openwith and openwith_playlists and openwith_subs; Flags: runhidden waituntilterminated
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\scripts\register-open-with.ps1"" -Unregister -ExePath ""{app}\{#MyAppExeName}"""; Flags: runhidden waituntilterminated; RunOnceId: "UnregisterOpenWith"
