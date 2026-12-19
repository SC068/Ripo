Option Explicit
Dim shell, files, root, command, argument, result
Set shell = CreateObject("WScript.Shell")
Set files = CreateObject("Scripting.FileSystemObject")
root = files.GetParentFolderName(WScript.ScriptFullName)
command = """" & root & "\.venv\Scripts\python.exe"" """ & root & "\scripts\update_chrome_extension.py"""
For Each argument In WScript.Arguments
    command = command & " """ & argument & """"
Next
shell.CurrentDirectory = root
result = shell.Run(command, 1, True)
WScript.Quit result
