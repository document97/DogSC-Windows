; DogSC for Windows — Inno Setup 6 Installer Script
; Build via:
;   ISCC.exe /DAppVersion=0.2.1 /DSourceDir=..\dist\DogSC /DOutputDir=..\dist\release installer\DogSC.iss

#ifndef AppVersion
  #define AppVersion "0.4.3"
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
Name: "assocdogsc"; Description: "Associate .dogsc and .dogscproject files with DogSC"; GroupDescription: "System integration:"
Name: "addtopath"; Description: "Add DogSC folder to PATH (enables dogsc-cli in terminal / MCP)"; GroupDescription: "System integration:"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\DogSC"; Filename: "{app}\dogsc.exe"; IconFilename: "{app}\dogsc.exe"
Name: "{autodesktop}\DogSC"; Filename: "{app}\dogsc.exe"; IconFilename: "{app}\dogsc.exe"; Tasks: desktopicon

[Registry]
; .dogsc and .dogscproject bundle/file association (per-user or all-users via HKA)
Root: HKA; Subkey: "Software\Classes\.dogsc"; ValueType: string; ValueName: ""; ValueData: "DogSC.Project"; Flags: uninsdeletevalue; Tasks: assocdogsc
Root: HKA; Subkey: "Software\Classes\.dogscproject"; ValueType: string; ValueName: ""; ValueData: "DogSC.Project"; Flags: uninsdeletevalue; Tasks: assocdogsc
Root: HKA; Subkey: "Software\Classes\DogSC.Project"; ValueType: string; ValueName: ""; ValueData: "DogSC Recording Project"; Flags: uninsdeletekey; Tasks: assocdogsc
Root: HKA; Subkey: "Software\Classes\DogSC.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\dogsc.exe,0"; Tasks: assocdogsc
Root: HKA; Subkey: "Software\Classes\DogSC.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\dogsc.exe"" ""%1"""; Tasks: assocdogsc

[Run]
Filename: "{app}\dogsc.exe"; Description: "{cm:LaunchProgram,DogSC}"; Flags: nowait postinstall skipifsilent

[Code]
const
  UserEnvKey = 'Environment';
  SystemEnvKey = 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment';

function StripTrailingBackslash(S: string): string;
begin
  Result := S;
  while (Length(Result) > 3) and (Result[Length(Result)] = '\') do
    Delete(Result, Length(Result), 1);
end;

procedure GetEnvHiveAndKey(var RootKey: Integer; var SubKey: string);
begin
  if IsAdminInstallMode then
  begin
    RootKey := HKEY_LOCAL_MACHINE;
    SubKey := SystemEnvKey;
  end
  else
  begin
    RootKey := HKEY_CURRENT_USER;
    SubKey := UserEnvKey;
  end;
end;

procedure AddToUserPath(DirToAdd: string);
var
  RootKey: Integer;
  SubKey, OrigPath, Remain, Entry, NormTarget: string;
  P: Integer;
begin
  GetEnvHiveAndKey(RootKey, SubKey);
  NormTarget := UpperCase(StripTrailingBackslash(DirToAdd));
  if not RegQueryStringValue(RootKey, SubKey, 'Path', OrigPath) then
    OrigPath := '';
  Remain := OrigPath;
  while Remain <> '' do
  begin
    P := Pos(';', Remain);
    if P = 0 then
    begin
      Entry := Remain;
      Remain := '';
    end
    else
    begin
      Entry := Copy(Remain, 1, P - 1);
      Delete(Remain, 1, P);
    end;
    if (Entry <> '') and (UpperCase(StripTrailingBackslash(Entry)) = NormTarget) then
      Exit;
  end;
  if (OrigPath <> '') and (OrigPath[Length(OrigPath)] <> ';') then
    OrigPath := OrigPath + ';';
  OrigPath := OrigPath + StripTrailingBackslash(DirToAdd);
  RegWriteExpandStringValue(RootKey, SubKey, 'Path', OrigPath);
end;

procedure RemoveFromUserPath(DirToRemove: string);
var
  RootKey: Integer;
  SubKey, OrigPath, NewPath, Entry, NormTarget: string;
  P: Integer;
begin
  GetEnvHiveAndKey(RootKey, SubKey);
  NormTarget := UpperCase(StripTrailingBackslash(DirToRemove));
  if not RegQueryStringValue(RootKey, SubKey, 'Path', OrigPath) then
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
    if (Entry <> '') and (UpperCase(StripTrailingBackslash(Entry)) <> NormTarget) then
    begin
      if NewPath <> '' then
        NewPath := NewPath + ';';
      NewPath := NewPath + Entry;
    end;
  end;
  RegWriteExpandStringValue(RootKey, SubKey, 'Path', NewPath);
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
