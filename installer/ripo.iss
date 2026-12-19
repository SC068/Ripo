; The only Windows distribution format. Payload is the verified native application.
#ifndef PayloadDir
  #error PayloadDir is required
#endif
#ifndef OutputDir
  #error OutputDir is required
#endif
#ifndef GeneratedDir
  #error GeneratedDir is required
#endif
#ifndef ProductVersion
  #define ProductVersion "1.1.0"
#endif

[Setup]
AppId={{3E0855AC-34FC-48B1-8900-F26137F829CE}
AppName=Ripo
SetupMutex=Ripo-Installer-3E0855AC-34FC-48B1-8900-F26137F829CE
SetupLogging=yes
AppVersion={#ProductVersion}
AppPublisher=SC068 and Ripo contributors
AppPublisherURL=https://github.com/SC068/Ripo
DefaultDirName={localappdata}\Programs\Ripo
UsePreviousAppDir=yes
DisableDirPage=no
DirExistsWarning=no
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir={#OutputDir}
OutputBaseFilename=Ripo-Setup
SetupIconFile={#PayloadDir}\assets\foldera.ico
UninstallDisplayIcon={app}\Ripo.exe
Compression=lzma2/fast
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
RestartApplications=no
AllowNoIcons=no
DisableProgramGroupPage=yes
Uninstallable=yes
ChangesAssociations=no
AlwaysRestart=no

#include GeneratedDir + "\installer-languages.iss"

[Files]
Source: "{#UpdateGuard}"; DestName: "ripo-update-guard.exe"; Flags: dontcopy
Source: "{#UpdateGuard}"; DestDir: "{app}"; DestName: "ripo-update-guard.exe"; Flags: ignoreversion
Source: "{#PayloadDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#GeneratedDir}\installer-owned-files.txt"; Flags: dontcopy
Source: "{#GeneratedDir}\installer-owned-files.txt"; DestDir: "{app}"; DestName: ".ripo-installed-files.txt"; Flags: ignoreversion; Attribs: hidden

[Icons]
Name: "{autodesktop}\Ripo"; Filename: "{app}\Ripo.exe"; WorkingDir: "{app}"; IconFilename: "{app}\assets\foldera.ico"; AppUserModelID: "Foldera.Yingji.Desktop"
Name: "{autoprograms}\Ripo"; Filename: "{app}\Ripo.exe"; WorkingDir: "{app}"; IconFilename: "{app}\assets\foldera.ico"; AppUserModelID: "Foldera.Yingji.Desktop"

[Code]
var
  PreviousFiles, NewFiles: TArrayOfString;
  NewNames: TStringList;
  ForceCloseButton: TNewButton;
  BlockedByRunningApplication: Boolean;

#include "running_processes.iss"

function GetFileAttributes(Name: String): Cardinal;
  external 'GetFileAttributesW@kernel32.dll stdcall';

function SafeRelativeName(Name: String): Boolean;
var I: Integer; Part: String;
begin
  Result := False;
  if Name = '' then Exit;
  if (Pos(':', Name) > 0) or (Name[1] = '\') or (Name[1] = '/') then Exit;
  StringChangeEx(Name, '/', '\', True);
  Part := '';
  for I := 1 to Length(Name) + 1 do begin
    if (I > Length(Name)) or (Name[I] = '\') then begin
      if (Part = '') or (Part = '.') or (Part = '..') then Exit;
      Part := '';
    end else Part := Part + Name[I];
  end;
  Result := True;
end;

function HasLinkedParent(Name: String): Boolean;
var I: Integer; Path: String; Attributes: Cardinal;
begin
  Path := ExpandConstant('{app}');
  for I := 4 to Length(Path) do begin
    if Path[I] = '\' then begin
      Attributes := GetFileAttributes(Copy(Path, 1, I - 1));
      if (Attributes <> $FFFFFFFF) and ((Attributes and $400) <> 0) then begin Result := True; Exit; end;
    end;
  end;
  Attributes := GetFileAttributes(Path);
  Result := (Attributes <> $FFFFFFFF) and ((Attributes and $400) <> 0);
  if Result then Exit;
  StringChangeEx(Name, '/', '\', True);
  for I := 1 to Length(Name) do begin
    if Name[I] = '\' then begin
      Attributes := GetFileAttributes(AddBackslash(Path) + Copy(Name, 1, I - 1));
      if (Attributes <> $FFFFFFFF) and ((Attributes and $400) <> 0) then begin Result := True; Exit; end;
    end;
  end;
  Attributes := GetFileAttributes(AddBackslash(Path) + Name);
  Result := (Attributes <> $FFFFFFFF) and ((Attributes and $400) <> 0);
end;

procedure ForceCloseClick(Sender: TObject);
var Closed, BackEnabled, CancelEnabled: Boolean;
begin
  if WizardSilent or not BlockedByRunningApplication or (WizardForm.CurPageID <> wpPreparing) then Exit;
  BackEnabled := WizardForm.BackButton.Enabled;
  CancelEnabled := WizardForm.CancelButton.Enabled;
  ForceCloseButton.Enabled := False;
  WizardForm.BackButton.Enabled := False;
  WizardForm.CancelButton.Enabled := False;
  try
    Closed := ForceCloseApplication;
  finally
    ForceCloseButton.Enabled := True;
    WizardForm.BackButton.Enabled := BackEnabled;
    WizardForm.CancelButton.Enabled := CancelEnabled;
  end;
  if Closed then begin
    { Re-enter the normal preparation path; Next on the failed preparing page would bypass it. }
    WizardForm.BackButton.OnClick(WizardForm.BackButton);
    WizardForm.NextButton.OnClick(WizardForm.NextButton);
  end else
    MsgBox(CustomMessage('ForceCloseFailed'), mbError, MB_OK);
end;

procedure InitializeWizard;
begin
  ForceCloseButton := TNewButton.Create(WizardForm);
  ForceCloseButton.Parent := WizardForm.PreparingPage;
  ForceCloseButton.Caption := CustomMessage('ForceClose');
  ForceCloseButton.Width := WizardForm.CalculateButtonWidth([ForceCloseButton.Caption]);
  if ForceCloseButton.Width > WizardForm.PreparingPage.ClientWidth then
    ForceCloseButton.Width := WizardForm.PreparingPage.ClientWidth;
  ForceCloseButton.Height := WizardForm.NextButton.Height;
  ForceCloseButton.Left := 0;
  ForceCloseButton.Top := WizardForm.PreparingPage.ClientHeight - ForceCloseButton.Height;
  ForceCloseButton.Anchors := [akLeft, akBottom];
  ForceCloseButton.OnClick := @ForceCloseClick;
  ForceCloseButton.Visible := False;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  ForceCloseButton.Visible := (CurPageID = wpPreparing) and BlockedByRunningApplication and not WizardSilent;
  if ForceCloseButton.Visible then begin
    WizardForm.PreparingMemo.Height := ForceCloseButton.Top - ScaleY(8) - WizardForm.PreparingMemo.Top;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var I, Separator: Integer; Name, Directory: String;
begin
  Result := '';
  BlockedByRunningApplication := False;
  ForceCloseButton.Visible := False;
  Directory := RemoveBackslashUnlessRoot(ExpandConstant('{app}'));
  if (Length(Directory) <= 3) or
     (CompareText(Directory, ExpandConstant('{win}')) = 0) or
     (CompareText(Directory, ExpandConstant('{%USERPROFILE}')) = 0) or
     (CompareText(Directory, ExpandConstant('{localappdata}')) = 0) or HasLinkedParent('') then begin
    Result := CustomMessage('UnsafeDirectory'); Exit;
  end;
  ExtractTemporaryFile('installer-owned-files.txt');
  if not LoadStringsFromFile(ExpandConstant('{tmp}\installer-owned-files.txt'), NewFiles) then begin
    Result := CustomMessage('UnsafeDirectory'); Exit;
  end;
  if NewNames <> nil then NewNames.Free;
  NewNames := TStringList.Create;
  NewNames.Sorted := True;
  for I := 0 to GetArrayLength(NewFiles) - 1 do begin
    Separator := Pos('|', NewFiles[I]);
    Name := Copy(NewFiles[I], Separator + 1, MaxInt);
    if (Separator <> 65) or not SafeRelativeName(Name) or HasLinkedParent(Name) then begin
      Result := CustomMessage('UnsafeDirectory'); Exit;
    end;
    NewNames.Add(Name);
  end;
  LoadStringsFromFile(ExpandConstant('{app}\.ripo-installed-files.txt'), PreviousFiles);
  if not ForceCloseApplication then begin
    BlockedByRunningApplication := True;
    ForceCloseButton.Visible := not WizardSilent;
    Result := CustomMessage('ApplicationRunningUpdate'); Exit;
  end;
end;

procedure RemoveObsoleteProgramFiles;
var I, Separator: Integer; Name, FileName, ExpectedHash: String;
begin
  for I := 0 to GetArrayLength(PreviousFiles) - 1 do begin
    Separator := Pos('|', PreviousFiles[I]);
    if Separator = 65 then begin
      ExpectedHash := Copy(PreviousFiles[I], 1, 64);
      Name := Copy(PreviousFiles[I], 66, MaxInt);
      if SafeRelativeName(Name) and not HasLinkedParent(Name) then begin
        FileName := AddBackslash(ExpandConstant('{app}')) + Name;
        if (NewNames.IndexOf(Name) < 0) and FileExists(FileName) then begin
          try
            if CompareText(GetSHA256OfFile(FileName), ExpectedHash) = 0 then DeleteFile(FileName);
          except
            Log('Preserved an obsolete file that could not be safely verified.');
          end;
        end;
      end;
    end;
  end;
end;

procedure RemoveLegacyShortcut(Directory: String);
var OldLink, Target: String; Shell, Shortcut: Variant;
begin
  OldLink := AddBackslash(Directory) + #26144#38598 + '.lnk';
  if not FileExists(OldLink) then Exit;
  try
    Shell := CreateOleObject('WScript.Shell');
    Shortcut := Shell.CreateShortcut(OldLink);
    Target := Shortcut.TargetPath;
    if (CompareText(Target, ExpandConstant('{app}\Ripo.exe')) = 0) or
       (CompareText(Target, AddBackslash(ExpandConstant('{app}')) + #26144#38598 + '.exe') = 0) then
      DeleteFile(OldLink);
  except
    Log('Could not inspect a legacy shortcut; preserved it.');
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
    RemoveObsoleteProgramFiles;
    RemoveLegacyShortcut(ExpandConstant('{autodesktop}'));
    RemoveLegacyShortcut(ExpandConstant('{autoprograms}'));
  end;
end;

function InitializeUninstall: Boolean;
begin
  Result := not ApplicationRunning(True);
  if not Result and not UninstallSilent then MsgBox(CustomMessage('ApplicationRunning'), mbError, MB_OK);
end;
