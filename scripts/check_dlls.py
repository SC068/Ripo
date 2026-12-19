from pathlib import Path
import pefile
base=Path(__file__).resolve().parents[1]
for p in [base/'dist/Foldera/_internal/VCRUNTIME140.dll',base/'dist/Foldera/_internal/PySide6/VCRUNTIME140.dll',base/'dist/Foldera/_internal/PySide6/MSVCP140.dll',Path('C:/Windows/System32/VCRUNTIME140.dll'),Path('C:/Windows/System32/MSVCP140.dll'),Path('C:/Windows/System32/ucrtbase.dll'),base/'dist/Foldera/_internal/ucrtbase.dll']:
 pe=pefile.PE(str(p)); f=pe.VS_FIXEDFILEINFO[0]
 print(p, (f.FileVersionMS>>16, f.FileVersionMS&65535,f.FileVersionLS>>16,f.FileVersionLS&65535))
search=[base/'dist/Foldera/_internal',base/'dist/Foldera/_internal/PySide6',base/'dist/Foldera/_internal/shiboken6',Path('C:/Windows/System32')]
seen=set()
def check(p):
 if p.name.lower() in seen:return
 seen.add(p.name.lower())
 pe=pefile.PE(str(p))
 for dep in getattr(pe,'DIRECTORY_ENTRY_IMPORT',[]):
  name=dep.dll.decode()
  if name.lower().startswith(('api-','ext-')):continue
  dll=next((d/name for d in search if (d/name).exists()),None)
  if not dll:print('NOT FOUND',p.name,name);continue
  target=pefile.PE(str(dll))
  exports={x.name for x in getattr(target,'DIRECTORY_ENTRY_EXPORT',[]).symbols if x.name} if hasattr(target,'DIRECTORY_ENTRY_EXPORT') else set()
  for func in dep.imports:
   if func.name and func.name not in exports:print('MISSING SYMBOL',p.name,'->',dll,func.name)
  if dll.parent!=Path('C:/Windows/System32'):check(dll)
check(base/'dist/Foldera/_internal/PySide6/QtCore.pyd')
