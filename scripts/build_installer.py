"""Internal EXE installer builder for the single Windows packaging pipeline."""
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
try:
    from .setup_installer_tools import ensure_compiler
    from .build_update_guard import ensure_update_guard
except ImportError:
    from setup_installer_tools import ensure_compiler
    from build_update_guard import ensure_update_guard

ROOT=Path(__file__).resolve().parents[1]
APP_ID='{3E0855AC-34FC-48B1-8900-F26137F829CE}'
LOCALES={'zh-Hans':('zhHans','ChineseSimplified'),'zh-Hant':('zhHant','ChineseTraditional'),'en':('english',None),'ja':('japanese','Japanese'),'ko':('korean','Korean'),'es':('spanish','Spanish'),'fr':('french','French'),'de':('german','German'),'ru':('russian','Russian')}


def digest(path):
    result=hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda:stream.read(1024*1024),b''):result.update(block)
    return result.hexdigest()


def verify_release(payload):
    metadata=json.loads((payload/'ripo-package.json').read_text(encoding='utf-8'))
    parity=json.loads((payload/'package-parity.json').read_text(encoding='utf-8'))
    if metadata.get('license')!='MIT' or not metadata.get('revision') or metadata.get('tested') is not True:
        raise RuntimeError('Expected a tested MIT release')
    if parity.get('status')!='passed' or parity.get('shared_startup',{}).get('status')!='ok':
        raise RuntimeError('Package parity or startup check failed')
    for name in ('LICENSE','NOTICE'):
        if not (payload/name).is_file() or (payload/name).read_bytes()!=(ROOT/name).read_bytes():
            raise RuntimeError('Missing or altered attribution: '+name)
    for path in payload.rglob('*'):
        name=path.name.lower()
        if (name.startswith(('.license-', '.env')) or name in {'.git','.chrome-extension-dev','package-license.json','ripo.integrity.json'}
                or path.suffix.lower() in {'.key','.pfx','.p12','.pdb','.ilk','.obj'}
                or (path.is_file() and name.endswith('.pem') and b'PRIVATE KEY-----' in path.read_bytes())):
            raise RuntimeError('Unexpected private or development file: '+str(path.relative_to(payload)))


def build_installer(payload,output_directory):
    payload,output_directory=Path(payload).resolve(),Path(output_directory).resolve()
    verify_release(payload)
    expected=json.loads((payload/'package-files.json').read_text(encoding='utf-8'))
    expected['package-files.json']=digest(payload/'package-files.json')
    actual={p.relative_to(payload).as_posix():p for p in payload.rglob('*') if p.is_file()}
    if set(actual)!=set(expected) or any(digest(actual[name])!=value for name,value in expected.items()):
        raise RuntimeError('Installer payload changed after verification')
    guard=ensure_update_guard()
    compiler=ensure_compiler();output_directory.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='ripo-installer-source-',dir=ROOT/'build') as temporary:
        generated=Path(temporary)
        languages=['[Languages]']
        custom=['[CustomMessages]']
        for code,(name,language_file) in LOCALES.items():
            messages=compiler.parent/'Languages'/(language_file+'.isl') if language_file else compiler.parent/'Default.isl'
            languages.append(f'Name: "{name}"; MessagesFile: "{messages}"')
            table=json.loads((ROOT/'cpp/resources/i18n'/(code+'.json')).read_text(encoding='utf-8'))
            for key,identifier in [('installer.running','ApplicationRunning'),('installer.running_update','ApplicationRunningUpdate'),
                                   ('installer.force_close','ForceClose'),('installer.force_close_failed','ForceCloseFailed'),
                                   ('installer.unsafe_directory','UnsafeDirectory')]:
                custom.append(name+'.'+identifier+'='+table[key].replace('\n','%n'))
        (generated/'installer-languages.iss').write_text('\n'.join(languages+['']+custom)+'\n',encoding='utf-8-sig')
        (generated/'installer-owned-files.txt').write_text(''.join(value+'|'+name.replace('/','\\')+'\n' for name,value in sorted(expected.items())),encoding='utf-8-sig')
        subprocess.run([str(compiler),'/Qp','/DPayloadDir='+str(payload),'/DOutputDir='+str(output_directory),'/DGeneratedDir='+str(generated),'/DUpdateGuard='+str(guard),'/DProductVersion=1.1.0',str(ROOT/'installer/ripo.iss')],cwd=ROOT,check=True)
    installer=output_directory/'Ripo-Setup.exe'
    if not installer.is_file():raise RuntimeError('The EXE installer was not generated')
    report={'status':'passed','format':'windows-exe-installer','app_id':APP_ID,'license':'MIT','sha256':digest(installer),'bytes':installer.stat().st_size,'verified_payload_files':len(actual),'private_material_excluded':True,'update_guard_sha256':digest(guard),'desktop_shortcut':True,'remember_install_directory':True,'preserve_user_data':True}
    installer.with_suffix('.verification.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    return installer
