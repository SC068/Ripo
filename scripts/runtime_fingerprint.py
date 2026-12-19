"""Compare the actual Python production modules, not just dependency version labels."""
import ctypes,hashlib,json,site,sys
from pathlib import Path
from PySide6.QtCore import qVersion
from PySide6.QtNetwork import QLocalSocket
import PySide6,shiboken6,PIL,PIL._imaging,_ssl
import ssl


def snapshot():
    kernel=ctypes.WinDLL('kernel32');kernel.GetModuleHandleW.restype=ctypes.c_void_p
    kernel.GetModuleFileNameW.argtypes=(ctypes.c_void_p,ctypes.c_wchar_p,ctypes.c_ulong)
    binaries={};locations={}
    for name in (f'python{sys.version_info.major}{sys.version_info.minor}.dll','Qt6Core.dll','Qt6Network.dll','pyside6.abi3.dll','shiboken6.abi3.dll','msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll','libcrypto-1_1.dll','libssl-1_1.dll'):
        handle=kernel.GetModuleHandleW(name)
        if not handle:continue
        buffer=ctypes.create_unicode_buffer(32768);kernel.GetModuleFileNameW(handle,buffer,len(buffer))
        path=Path(buffer.value);binaries[name]=hashlib.sha256(path.read_bytes()).hexdigest();locations[name]=str(path)
    for name,module in (('PySide6',PySide6),('shiboken6',shiboken6),('PIL',PIL),('_imaging',PIL._imaging),('_ssl',_ssl)):
        path=Path(module.__file__);binaries[name]=hashlib.sha256(path.read_bytes()).hexdigest();locations[name]=str(path)
    return {'behavior':{'python':sys.version,'qt':qVersion(),'pillow':PIL.__version__,'ssl':ssl.OPENSSL_VERSION,'frozen':bool(getattr(sys,'frozen',False)),'isolated':sys.flags.isolated,'ignore_environment':sys.flags.ignore_environment,'user_site':site.ENABLE_USER_SITE,'binaries':binaries},'locations':locations,'interpreter':sys.executable,'prefix':sys.prefix,'base_prefix':sys.base_prefix,'search_paths':sys.path}

if __name__=='__main__':print(json.dumps(snapshot(),ensure_ascii=True,indent=2))
