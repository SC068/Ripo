// Process inspection and lock release run in a separate x64 executable with a static runtime.
// Never start the target installation's Python while preparing to replace its DLLs/PYDs.
function RunUpdateGuard(CloseProcesses, ForUninstall: Boolean): Boolean;
var Executable, Mode, Report: String; Details: AnsiString; ExitCode: Integer;
begin
  Result := False;
  if ForUninstall then
    Executable := ExpandConstant('{app}\ripo-update-guard.exe')
  else begin
    ExtractTemporaryFile('ripo-update-guard.exe');
    Executable := ExpandConstant('{tmp}\ripo-update-guard.exe');
  end;
  if not FileExists(Executable) then Exit;
  Mode := '--check';
  if CloseProcesses then Mode := '--close';
  Report := ExpandConstant('{tmp}\ripo-update-guard.log');
  if not Exec(Executable, Mode + ' "' + RemoveBackslashUnlessRoot(ExpandConstant('{app}')) + '" "' + Report + '"',
              ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, ExitCode) then begin
    Log('Cannot start the standalone installation lock guard.'); Exit;
  end;
  if LoadStringFromFile(Report, Details) then Log(Details);
  Result := ExitCode = 0;
end;

function ApplicationRunning(ForUninstall: Boolean): Boolean;
begin
  Result := not RunUpdateGuard(False, ForUninstall);
end;

function ForceCloseApplication: Boolean;
begin
  Result := RunUpdateGuard(True, False);
end;
