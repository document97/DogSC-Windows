; DogSC for Windows — Inno Setup 6 Installer Script
; Build via:
;   ISCC.exe /DAppVersion=0.2.1.1 /DSourceDir=..\dist\DogSC /DOutputDir=..\dist\release installer\DogSC.iss

#ifndef AppVersion
  #define AppVersion "0.2.1.1"
#endif
#ifndef SourceDir
  #define SourceDir "..\dist\DogSC"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist\release"
#endif
#ifndef RepoUrl
  #define RepoUrl "https://github.com/document97/DogSC-Windows"
#endif

[Setup]
AppId={{6D2B8E5B-9A4D-4F1D-A7C2-0E44B4C9E211}
AppName=DogSC
AppVersion={#AppVersion}
AppVerName=DogSC {#AppVersion}
AppPublisher=DogSC
AppPublisherURL={#RepoUrl}
AppSupportURL={#RepoUrl}/issues
AppUpdatesURL={#RepoUrl}/releases
DefaultDirName={autopf}\DogSC
DefaultGroupName=DogSC
AllowNoIcons=yes
LicenseFile=..\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=DogSC-v{#AppVersion}-win64-setup
SetupIconFile=..\resources\dogsc.ico
UninstallDisplayIcon={app}\dogsc.exe
UninstallDisplayName=DogSC {#AppVersion}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ChangesAssociations=yes
ChangesEnvironment=yes
CloseApplications=yes
RestartApplications=no
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "assocdogsc"; Description: "Associate .dogsc project files with DogSC"; GroupDescription: "System integration:"
Name: "addtopath"; Description: "Add DogSC folder to user PATH (enables dogsc-cli in terminal / MCP)"; GroupDescription: "System integration:"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\DogSC"; Filename: "{app}\dogsc.exe"; IconFilename: "{app}\dogsc.exe"
Name: "{autodesktop}\DogSC"; Filename: "{app}\dogsc.exe"; IconFilename: "{app}\dogsc.exe"; Tasks: desktopicon

[Registry]
; .dogsc project bundle/file association (per-user or all-users via HKA)
Root: HKA; Subkey: "Software\Classes\.dogsc"; ValueType: string; ValueName: ""; ValueData: "DogSC.Project"; Flags: uninsdeletevalue; Tasks: assocdogsc
Root: HKA; Subkey: "Software\Classes\DogSC.Project"; ValueType: string; ValueName: ""; ValueData: "DogSC Recording Project"; Flags: uninsdeletekey; Tasks: assocdogsc
Root: HKA; Subkey: "Software\Classes\DogSC.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\dogsc.exe,0"; Tasks: assocdogsc
Root: HKA; Subkey: "Software\Classes\DogSC.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\dogsc.exe"" ""%1"""; Tasks: assocdogsc

[Run]
Filename: "{app}\dogsc.exe"; Description: "{cm:LaunchProgram,DogSC}"; Flags: nowait postinstall skipifsilent

[Code]
const
  EnvKey = 'Environment';

procedure AddToUserPath(DirToAdd: string);
var
  OrigPath: string;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', OrigPath) then
    OrigPath := '';
  if Pos(';' + UpperCase(DirToAdd) + ';', ';' + UpperCase(OrigPath) + ';') > 0 then
    Exit;
  if (OrigPath <> '') and (OrigPath[Length(OrigPath)] <> ';') then
    OrigPath := OrigPath + ';';
  OrigPath := OrigPath + DirToAdd;
  RegWriteExpandStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', OrigPath);
end;

procedure RemoveFromUserPath(DirToRemove: string);
var
  OrigPath, NewPath, Entry: string;
  P: Integer;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', OrigPath) then
    Exit;
  NewPath := '';
  while OrigPath <> '' do
  begin
    P := Pos(';', OrigPath);
    if P = 0 then
    begin
      Entry := OrigPath;
      OrigPath := '';
    end
    else
    begin
      Entry := Copy(OrigPath, 1, P - 1);
      Delete(OrigPath, 1, P);
    end;
    if (Entry <> '') and (UpperCase(Entry) <> UpperCase(DirToRemove)) then
    begin
      if NewPath <> '' then
        NewPath := NewPath + ';';
      NewPath := NewPath + Entry;
    end;
  end;
  RegWriteExpandStringValue(HKEY_CURRENT_USER, EnvKey, 'Path', NewPath);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then
    AddToUserPath(ExpandConstant('{app}'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
    RemoveFromUserPath(ExpandConstant('{app}'));
end;
