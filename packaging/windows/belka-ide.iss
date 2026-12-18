; Instalador do Belka IDE para Windows (Inno Setup 6), por usuário, sem administrador.
; Uso: ISCC /DAppVersion=<versão> /DStageDir=<pasta com os .exe e DLLs> packaging\windows\belka-ide.iss

#ifndef AppVersion
  #error Informe a versão com /DAppVersion=...
#endif
#ifndef StageDir
  #error Informe a pasta de staging com /DStageDir=...
#endif

[Setup]
AppId={{56326309-F597-4CC1-B611-D490C7B548D8}
AppName=Belka IDE
AppVersion={#AppVersion}
AppVerName=Belka IDE {#AppVersion}
AppPublisher=thiemmerich
AppPublisherURL=https://github.com/thiemmerich/belka-ide
AppSupportURL=https://github.com/thiemmerich/belka-ide/issues
DefaultDirName={localappdata}\Programs\Belka IDE\{#AppVersion}
DisableDirPage=yes
UsePreviousAppDir=no
DefaultGroupName=Belka IDE
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
CloseApplications=no
RestartApplications=no
SetupIconFile=belka-ide.ico
UninstallDisplayIcon={app}\belka-ide.ico
OutputDir=..\..\dist
OutputBaseFilename=Belka_IDE-{#AppVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "brazilianportuguese"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "belka-ide.ico"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Belka IDE"; Filename: "{app}\belka-ide.exe"; IconFilename: "{app}\belka-ide.ico"; WorkingDir: "{app}"
Name: "{autodesktop}\Belka IDE"; Filename: "{app}\belka-ide.exe"; IconFilename: "{app}\belka-ide.ico"; WorkingDir: "{app}"; Tasks: desktopicon
