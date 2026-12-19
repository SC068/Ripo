"""Refresh the development EXE entry point for the shared native application."""
import os
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parent.parent


def main():
    windows = Path(os.environ.get("WINDIR", "C:/Windows"))
    compiler = windows / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    if not compiler.exists():
        compiler = windows / "Microsoft.NET/Framework/v4.0.30319/csc.exe"
    staged = ROOT / "build/launcher/Ripo.exe"
    staged.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [str(compiler), "/nologo", "/target:winexe", "/platform:anycpu",
         "/optimize+", "/reference:System.Windows.Forms.dll",
         "/win32icon:" + str(ROOT / "assets/foldera.ico"),
         "/out:" + str(staged), str(ROOT / "scripts/launcher.cs")],
        cwd=ROOT, check=True,
    )
    os.replace(staged, ROOT / "Ripo.exe")
    print("Built:", ROOT / "Ripo.exe")


if __name__ == "__main__":
    main()
