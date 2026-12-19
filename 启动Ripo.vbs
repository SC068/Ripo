Option Explicit
Dim fso, shell, folder, pythonw
Set fso = CreateObject("Scripting.FileSystemObject")
Set shell = CreateObject("WScript.Shell")
folder = fso.GetParentFolderName(WScript.ScriptFullName)
pythonw = folder & "\.venv\Scripts\pythonw.exe"
shell.CurrentDirectory = folder
If fso.FileExists(pythonw) Then
    shell.Run Chr(34) & pythonw & Chr(34) & " " & Chr(34) & folder & "\launch.py" & Chr(34), 0, False
Else
    shell.Run Chr(34) & folder & "\setup.cmd" & Chr(34), 1, True
    If fso.FileExists(pythonw) Then shell.Run Chr(34) & pythonw & Chr(34) & " " & Chr(34) & folder & "\launch.py" & Chr(34), 0, False
End If
