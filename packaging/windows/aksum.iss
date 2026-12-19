; AKSUM 3.0.1 Windows Installer (Inno Setup 6)
; Build on Windows:
;   powershell -ExecutionPolicy Bypass -File packaging\windows\build_windows_installer.ps1
; Or directly:
;   iscc /DMyAppVersion=3.0.1 /DStageDir=..\..\dist\AKSUM-win-stage packaging\windows\aksum.iss

#ifndef MyAppVersion
  #define MyAppVersion "3.0.1"
#endif
#ifndef StageDir
  #define StageDir "..\..\dist\AKSUM-win-stage"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\dist"
#endif

[Setup]
AppId={{8D6D47A2-4C94-49C6-8C6A-7E2D4C52E101}
AppName=AKSUM
AppVersion={#MyAppVersion}
AppVerName=AKSUM {#MyAppVersion}
AppPublisher=AKSUM Project
AppPublisherURL=https://github.com/zelalem-desta3/aksum
AppSupportURL=https://github.com/zelalem-desta3/aksum/issues
AppUpdatesURL=https://github.com/zelalem-desta3/aksum/releases
DefaultDirName={autopf}\AKSUM
DefaultGroupName=AKSUM
AllowNoIcons=yes
LicenseFile={#StageDir}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename=AKSUM-Setup-x64
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequiredOverridesAllowed=dialog commandline
ChangesEnvironment=yes
ChangesAssociations=yes
UninstallDisplayName=AKSUM {#MyAppVersion}
UninstallDisplayIcon={app}\bin\aksum.exe

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "modifypath"; Description: "Add AKSUM\bin to Windows PATH environment variable"; GroupDescription: "System integration:"
Name: "associateak"; Description: "Associate .ኣክ and .ak source files with AKSUM"; GroupDescription: "System integration:"
Name: "installfonts"; Description: "Install Noto Sans Ethiopic font for Ge'ez rendering if missing"; GroupDescription: "Fonts & Unicode:"; Check: NeedsGeezFontInstall
Name: "desktopicon"; Description: "Create a Desktop shortcut for AKSUM Shell (UTF-8)"; GroupDescription: "Additional icons:"; Flags: unchecked

[Files]
Source: "{#StageDir}\bin\*"; DestDir: "{app}\bin"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\lib\*"; DestDir: "{app}\lib"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\std\*"; DestDir: "{app}\std"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\runtime\*"; DestDir: "{app}\runtime"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\templates\*"; DestDir: "{app}\templates"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\examples\*"; DestDir: "{app}\examples"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\docs\*"; DestDir: "{app}\docs"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\fonts\*"; DestDir: "{app}\fonts"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\config\*"; DestDir: "{app}\config"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\VERSION"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\RELEASE_NOTES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\install.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\uninstall.ps1"; DestDir: "{app}"; Flags: ignoreversion
; Optional bundled OFL-1.1 Ethiopic TrueType fonts when present in stage
Source: "{#StageDir}\fonts\NotoSansEthiopic-Regular.ttf"; DestDir: "{autofonts}"; FontInstall: "Noto Sans Ethiopic"; Flags: onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist; Tasks: installfonts
Source: "{#StageDir}\fonts\NotoSansEthiopic-Bold.ttf"; DestDir: "{autofonts}"; FontInstall: "Noto Sans Ethiopic Bold"; Flags: onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist; Tasks: installfonts

[Icons]
Name: "{group}\AKSUM Shell (UTF-8 Ge'ez)"; Filename: "{cmd}"; Parameters: "/K ""chcp 65001 >nul && set AKSUM_HOME={app} && set PATH={app}\bin;%PATH% && cd /d %USERPROFILE%"""; WorkingDir: "%USERPROFILE%"
Name: "{group}\AKSUM Getting Started"; Filename: "{app}\docs\GETTING_STARTED.md"
Name: "{group}\AKSUM Standard Library API"; Filename: "{app}\docs\api\index.html"
Name: "{group}\Uninstall AKSUM"; Filename: "{uninstallexe}"
Name: "{autodesktop}\AKSUM Shell (UTF-8 Ge'ez)"; Filename: "{cmd}"; Parameters: "/K ""chcp 65001 >nul && set AKSUM_HOME={app} && set PATH={app}\bin;%PATH% && cd /d %USERPROFILE%"""; WorkingDir: "%USERPROFILE%"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Environment"; ValueType: expandsz; ValueName: "AKSUM_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue; Check: IsAdminInstallMode
Root: HKCU; Subkey: "Environment"; ValueType: expandsz; ValueName: "AKSUM_HOME"; ValueData: "{app}"; Flags: uninsdeletevalue; Check: not IsAdminInstallMode
; File associations (.ኣክ native Ge'ez source & .ak legacy alias)
Root: HKA; Subkey: "Software\Classes\.ኣክ"; ValueType: string; ValueName: ""; ValueData: "AKSUM.SourceFile"; Flags: uninsdeletevalue; Tasks: associateak
Root: HKA; Subkey: "Software\Classes\.ak"; ValueType: string; ValueName: ""; ValueData: "AKSUM.SourceFile"; Flags: uninsdeletevalue; Tasks: associateak
Root: HKA; Subkey: "Software\Classes\AKSUM.SourceFile"; ValueType: string; ValueName: ""; ValueData: "AKSUM Source File"; Flags: uninsdeletekey; Tasks: associateak
Root: HKA; Subkey: "Software\Classes\AKSUM.SourceFile\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\bin\aksum.exe,0"; Tasks: associateak
Root: HKA; Subkey: "Software\Classes\AKSUM.SourceFile\shell\open"; ValueType: string; ValueName: ""; ValueData: "Edit with Notepad"; Tasks: associateak
Root: HKA; Subkey: "Software\Classes\AKSUM.SourceFile\shell\open\command"; ValueType: string; ValueName: ""; ValueData: "notepad.exe ""%1"""; Tasks: associateak
Root: HKA; Subkey: "Software\Classes\AKSUM.SourceFile\shell\aksum_check"; ValueType: string; ValueName: ""; ValueData: "Check with AKSUM"; Tasks: associateak
Root: HKA; Subkey: "Software\Classes\AKSUM.SourceFile\shell\aksum_check\command"; ValueType: string; ValueName: ""; ValueData: """{app}\bin\aksum.exe"" check ""%1"""; Tasks: associateak

[Run]
Filename: "{app}\bin\aksum.exe"; Parameters: "--version"; Flags: runhidden waituntilterminated skipifdoesntexist; StatusMsg: "Verifying AKSUM compiler installation..."
Filename: "{cmd}"; Parameters: "/K ""chcp 65001 >nul && ""{app}\bin\aksum.exe"" doctor"""; Description: "Run aksum doctor to verify environment"; Flags: postinstall nowait skipifsilent unchecked

[Code]
function EnvRootKey: Integer;
begin
  if IsAdminInstallMode then
    Result := HKEY_LOCAL_MACHINE
  else
    Result := HKEY_CURRENT_USER;
end;

function EnvSubKey: String;
begin
  if IsAdminInstallMode then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

function NeedsGeezFontInstall: Boolean;
begin
  Result :=
    (not FileExists(ExpandConstant('{fonts}\NotoSansEthiopic-Regular.ttf'))) and
    (not FileExists(ExpandConstant('{fonts}\nyala.ttf'))) and
    (not FileExists(ExpandConstant('{fonts}\ebrima.ttf')));
end;

procedure AddToPath(BinDir: String);
var
  OrigPath, UpperPath, UpperBin: String;
begin
  if not RegQueryStringValue(EnvRootKey, EnvSubKey, 'Path', OrigPath) then
    OrigPath := '';
  UpperPath := ';' + Uppercase(OrigPath) + ';';
  UpperBin := ';' + Uppercase(BinDir) + ';';
  if Pos(UpperBin, UpperPath) = 0 then
  begin
    if (OrigPath <> '') and (OrigPath[Length(OrigPath)] <> ';') then
      OrigPath := OrigPath + ';';
    OrigPath := OrigPath + BinDir;
    RegWriteExpandStringValue(EnvRootKey, EnvSubKey, 'Path', OrigPath);
  end;
end;

procedure RemoveFromPath(BinDir: String);
var
  OrigPath, CheckOrig, Target: String;
  P: Integer;
begin
  if not RegQueryStringValue(EnvRootKey, EnvSubKey, 'Path', OrigPath) then
    Exit;
  CheckOrig := ';' + OrigPath + ';';
  Target := ';' + BinDir + ';';
  P := Pos(Uppercase(Target), Uppercase(CheckOrig));
  if P > 0 then
  begin
    Delete(CheckOrig, P, Length(Target) - 1);
    if (Length(CheckOrig) > 0) and (CheckOrig[1] = ';') then
      Delete(CheckOrig, 1, 1);
    if (Length(CheckOrig) > 0) and (CheckOrig[Length(CheckOrig)] = ';') then
      Delete(CheckOrig, Length(CheckOrig), 1);
    RegWriteExpandStringValue(EnvRootKey, EnvSubKey, 'Path', CheckOrig);
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    if WizardIsTaskSelected('modifypath') then
      AddToPath(ExpandConstant('{app}\bin'));
    if NeedsGeezFontInstall and (not FileExists(ExpandConstant('{app}\fonts\NotoSansEthiopic-Regular.ttf'))) then
    begin
      Log('Notice: No Ethiopic font detected; enable Windows Nyala/Ebrima or install Noto Sans Ethiopic.');
    end;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    RemoveFromPath(ExpandConstant('{app}\bin'));
  end;
end;
