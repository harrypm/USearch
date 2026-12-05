; USearch Windows setup (Inno Setup 6). Per-user install, no admin prompt:
;   %LOCALAPPDATA%\Programs\USearch
; USearch updates itself by running a newer setup with /VERYSILENT /DIR=<this folder>.
; The saved index and settings live outside the program folder
; (%LOCALAPPDATA%\USearch and HKCU\Software\USearch) and survive updates and uninstalling.
; Build (CI: .github/workflows/release.yml):
;   ISCC /DVersion=1.0.0 /DSrc=<deployed folder with usearch.exe> /DOut=<folder> packaging\windows\usearch.iss

#ifndef Version
  #define Version "0.0.0"
#endif
#ifndef Src
  #define Src "..\..\build-ucrt"
#endif
#ifndef Out
  #define Out "."
#endif

[Setup]
AppId={{E49022C9-D73C-47F7-8E1D-97B84FB11814}
AppName=USearch
AppVerName=USearch {#Version}
AppVersion={#Version}
AppComments=Universal Search: instant file name search
VersionInfoVersion={#Version}
DefaultDirName={localappdata}\Programs\USearch
DefaultGroupName=USearch
DisableProgramGroupPage=yes
DisableDirPage=auto
DisableReadyPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#Out}
OutputBaseFilename=usearch_{#Version}_windows_x86_64_setup
SetupIconFile=..\..\assets\icons\usearch.ico
UninstallDisplayIcon={app}\usearch.exe
UninstallDisplayName=USearch - Universal Search
LicenseFile=..\..\LICENSE
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=force
RestartApplications=no
SetupLogging=yes

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
Source: "{#Src}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[INI]
; Marker: this copy was installed by setup, so updates run the new setup (not unzip over the folder).
Filename: "{app}\installed-by-setup"; Section: "USearch"; Key: "installer"; String: "Inno Setup {#Version}"

[Icons]
Name: "{autoprograms}\USearch"; Filename: "{app}\usearch.exe"; Comment: "Instant file name search"
Name: "{autodesktop}\USearch"; Filename: "{app}\usearch.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\usearch.exe"; Description: "Start USearch"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: files; Name: "{app}\installed-by-setup"
