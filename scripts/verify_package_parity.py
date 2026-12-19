"""Fail deployment if source bytes or the actual loaded Python dependencies differ."""
import argparse,hashlib,json,os,subprocess,sys,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
try:
    from .package_runtime import runtime_dependency_files, standard_library_test
except ImportError:
    from package_runtime import runtime_dependency_files, standard_library_test


def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('package',type=Path);args=parser.parse_args();package=args.package.resolve()
    bases={'repo':ROOT,'python':Path(sys.base_prefix),'qt':Path(os.environ.get('FOLDERA_QT_SDK','C:/Qt/6.10.3/msvc2022_64')),'windows-crt':Path(os.environ['WINDIR'])/'System32'}
    sources=json.loads((package/'package-sources.json').read_text(encoding='utf-8'))
    def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()
    for target,entry in sources.items():
        source=Path(entry['path']) if entry['base']=='shader-sdk' else bases[entry['base']]/entry['path'];deployed=package/target
        if digest(source)!=entry['sha256'] or digest(deployed)!=entry['sha256']:raise RuntimeError('Source/package mismatch: '+target)
    required=['Ripo.exe','foldera_native.dll','LICENSE','NOTICE','licenses/Pillow.txt','licenses/qrcodegen.txt','platforms/qoffscreen.dll','launch.py','main.py','scripts/run_cpp.py','scripts/browser_support.py','scripts/install_chrome_extension.py','scripts/i18n_runtime.py','scripts/external_process.py','scripts/reset_test_config.py','scripts/runtime_fingerprint.py','scripts/firefox_extension.py','assets/browser-extensions/ripo-firefox.xpi','assets/browser-extensions/ripo-firefox.json','chrome-extension/native/foldera-chrome-host.exe']
    required += ['cpp/resources/i18n/'+code+'.json' for code in ('zh-Hans','zh-Hant','en','ja','ko','es','fr','de','ru')]
    for target in required:
        if target not in sources:raise RuntimeError('Required source artifact lacks provenance: '+target)
    for file,relative in runtime_dependency_files():
        if relative.as_posix() not in sources:raise RuntimeError('Development runtime dependency omitted: '+str(relative))
    # Multimedia is part of the production app; its exact source hashes are checked above.
    forbidden=('qt6pdf',)
    for file in package.rglob('*'):
        relative=file.relative_to(package)
        if file.is_file():
            if relative.is_relative_to('.venv/Scripts') and standard_library_test(relative.relative_to('.venv/Scripts')):
                raise RuntimeError('CPython test artifact deployed: '+str(relative))
            if relative.parts[0] in ('tests','build','design') or file.name=='foldera_native_tests.exe' or file.suffix.lower() in ('.pdb','.obj','.ilk'):
                raise RuntimeError('Development/test artifact deployed: '+str(relative))
        if file.is_file() and file.suffix.lower() in ('.dll','.exe','.pyd') and any(name in file.name.lower() for name in forbidden):
            raise RuntimeError('Unused PDF runtime deployed: '+str(file.relative_to(package)))
    clean=dict(os.environ)
    for key in tuple(clean):
        if key.upper().startswith(('_PYI_','PYTHON','QT_','QML')):clean.pop(key)
    clean['PYTHONDONTWRITEBYTECODE']='1'
    clean['PATH']=os.environ['WINDIR']+'/System32;'+os.environ['WINDIR']
    def fingerprint(executable,script,cwd):
        result=subprocess.run([str(executable),str(script)],cwd=cwd,env=clean,capture_output=True,text=True,encoding='utf-8',timeout=30)
        if result.returncode:raise RuntimeError(result.stderr)
        return json.loads(result.stdout)
    firefox_check=subprocess.run([str(package/'.venv/Scripts/python.exe'),'-c',"import sys;sys.path.insert(0,'scripts');from firefox_extension import verify;print(verify('.').name)"],cwd=package,env=clean,capture_output=True,text=True,encoding='utf-8',timeout=30)
    if firefox_check.returncode:raise RuntimeError(firefox_check.stderr)
    development=fingerprint(Path(sys.executable),ROOT/'scripts/runtime_fingerprint.py',ROOT)
    deployed=fingerprint(package/'.venv/Scripts/python.exe',package/'scripts/runtime_fingerprint.py',package)
    for location in [deployed['interpreter'],deployed['prefix'],deployed['base_prefix'],*deployed['locations'].values(),*deployed['search_paths']]:
        if location and not Path(location).resolve().is_relative_to(package):raise RuntimeError('Package resolved a development/external dependency: '+location)
    if development['behavior']!=deployed['behavior']:
        print(json.dumps({'development':development,'package':deployed},indent=2))
        raise RuntimeError('Loaded interpreter/dependency behavior differs from development')
    with tempfile.TemporaryDirectory(prefix='RipoParity-') as temporary:
        def startup(executable,launcher,cwd,name):
            data=Path(temporary)/name
            result=subprocess.run([str(executable),str(launcher),'--self-check','--data-dir',str(data)],cwd=cwd,env=clean,capture_output=True,timeout=30)
            if result.returncode:raise RuntimeError('Shared startup chain failed: '+result.stderr.decode('utf-8',errors='replace'))
            health=json.loads((data/'self-check.json').read_text(encoding='utf-8'))
            if health.get('status')!='ok':raise RuntimeError('Native startup health check failed')
            return health
        development_start=startup(Path(sys.executable),ROOT/'launch.py',ROOT,'development')
        package_start=startup(package/'.venv/Scripts/python.exe',package/'launch.py',package,'package')
        if development_start!=package_start:raise RuntimeError('Development/package startup behavior differs: '+json.dumps([development_start,package_start]))
    report={'status':'passed','verified_source_files':len(sources),'runtime':deployed['behavior'],'shared_startup':package_start}
    (package/'package-parity.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print('Source bytes and loaded runtime parity passed:',len(sources),'files',flush=True)
    return 0

if __name__=='__main__':raise SystemExit(main())
