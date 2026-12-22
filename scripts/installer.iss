#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif

[Setup]
AppId={{8E2B4B2A-6C4E-4B1B-9F7A-2D8F5E3A1C09}
AppName=VSTMic
AppVersion={#AppVersion}
AppPublisher=VSTMic
AppPublisherURL=https://github.com/Dinu-Bosii/VSTMic
AppSupportURL=https://github.com/Dinu-Bosii/VSTMic/issues
DefaultDirName={localappdata}\VSTMic
DefaultGroupName=VSTMic
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\assets\VSTMic.ico
UninstallDisplayIcon={app}\VSTMic.exe
OutputDir=..\build
OutputBaseFilename=VSTMic-Setup-x64
AppMutex=Local\VSTMic.Tray
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "..\build\windows\bin\Release\VSTMic.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\windows\bin\Release\VSTMic.UI.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\windows\bin\Release\VSTMic.Engine.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\windows\bin\Release\VSTMic.Plugin.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\windows\bin\Release\Microsoft.WindowsAppRuntime.Bootstrap.dll"; DestDir: "{app}"; Flags: ignoreversion
; Preserve existing user settings on upgrade.
Source: "..\src\config\defaults.json"; DestDir: "{app}"; DestName: "VSTMic.json"; Flags: onlyifdoesntexist
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\build\windows\_deps\steinberg-src\LICENSE.txt"; DestDir: "{app}"; DestName: "VST3-LICENSE.txt"; Flags: ignoreversion
Source: "..\build\winui\license.txt"; DestDir: "{app}"; DestName: "WinAppSDK-LICENSE.txt"; Flags: ignoreversion
Source: "..\build\winui\NOTICE.txt"; DestDir: "{app}"; DestName: "WinAppSDK-NOTICE.txt"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\VSTMic"; Filename: "{app}\VSTMic.exe"
Name: "{autodesktop}\VSTMic"; Filename: "{app}\VSTMic.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\VSTMic.exe"; Description: "{cm:LaunchProgram,VSTMic}"; Flags: nowait postinstall skipifsilent
