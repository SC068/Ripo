"""Use a pinned official Inno Setup compiler in portable mode under the ignored build directory."""
import hashlib
from pathlib import Path
import ssl
import subprocess
import urllib.request
import certifi

ROOT=Path(__file__).resolve().parents[1]
VERSION='6.7.4'
SHA256='a549929319f9120716677c685535ca4671e4b937b5fdc87e2585f32d8eb30e8c'
URL='https://github.com/jrsoftware/issrc/releases/download/is-6_7_4/innosetup-6.7.4.exe'


def ensure_compiler():
    directory=ROOT/'build/installer-tools';directory.mkdir(parents=True,exist_ok=True)
    compiler=directory/'compiler/ISCC.exe'
    installer=directory/('innosetup-'+VERSION+'.exe')
    if not compiler.is_file() and not installer.exists():
        with urllib.request.urlopen(URL,context=ssl.create_default_context(cafile=certifi.where()),timeout=60) as response:
            installer.write_bytes(response.read())
    if not compiler.is_file():
        if hashlib.sha256(installer.read_bytes()).hexdigest()!=SHA256:
            raise RuntimeError('Official installer compiler download hash mismatch')
        subprocess.run([str(installer),'/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/PORTABLE=1','/CURRENTUSER','/DIR='+str(compiler.parent)],check=True,timeout=120)
    if not compiler.is_file():raise RuntimeError('Portable Inno Setup compiler is missing')
    for name in ('ChineseSimplified','ChineseTraditional'):
        target=compiler.parent/'Languages'/(name+'.isl')
        if not target.exists():
            url='https://raw.githubusercontent.com/jrsoftware/issrc/is-6_7_4/Files/Languages/Unofficial/'+name+'.isl'
            with urllib.request.urlopen(url,context=ssl.create_default_context(cafile=certifi.where()),timeout=30) as response:
                target.write_bytes(response.read())
    return compiler


if __name__=='__main__':print(ensure_compiler())
