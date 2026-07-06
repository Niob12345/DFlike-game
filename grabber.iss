; Inno Setup script for Grabber — produces Grabber-Setup.exe.
; Build on Windows with: iscc /DAppVer=1.17.0 grabber.iss
; (the CI installs Inno Setup via Chocolatey and passes the version).

#ifndef AppVer
  #define AppVer "0.0.0"
#endif

[Setup]
AppName=Grabber
AppVersion={#AppVer}
AppPublisher=Grabber
DefaultDirName={autopf}\Grabber
DefaultGroupName=Grabber
UninstallDisplayIcon={app}\Grabber.exe
OutputDir=.
OutputBaseFilename=Grabber-Setup
Compression=lzma2
SolidCompression=yes
ArchitecturesInstallIn64BitMode=x64
SetupIconFile=grabber\icon.ico
WizardStyle=modern
PrivilegesRequiredOverridesAllowed=dialog

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "dist\Grabber.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Grabber"; Filename: "{app}\Grabber.exe"
Name: "{group}\Удалить Grabber"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Grabber"; Filename: "{app}\Grabber.exe"; Tasks: desktopicon

[Tasks]
Name: "desktopicon"; Description: "Создать ярлык на рабочем столе"; GroupDescription: "Ярлыки:"

[Run]
Filename: "{app}\Grabber.exe"; Description: "Запустить Grabber"; Flags: nowait postinstall skipifsilent
