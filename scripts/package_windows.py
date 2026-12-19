"""The sole Windows distribution: an EXE installer with safe updates."""
import argparse,hashlib,json,os,shutil,subprocess,sys,tempfile
from pathlib import Path
try:
    from .build_cpp import source_revision
    from .install_chrome_extension import ensure_host
    from .package_runtime import deploy_python
    from .firefox_extension import ARTIFACT, PROVENANCE, verify as verify_firefox
    from .build_installer import build_installer
    from .package_publish import check_destination, publish
except ImportError:
    from build_cpp import source_revision
    from install_chrome_extension import ensure_host
    from package_runtime import deploy_python
    from firefox_extension import ARTIFACT, PROVENANCE, verify as verify_firefox
    from build_installer import build_installer
    from package_publish import check_destination, publish
ROOT=Path(__file__).resolve().parents[1]


def deploy(destination,state):
    for name in ('check_ui_styles.py','check_i18n.py'):
        subprocess.run([sys.executable,str(ROOT/'scripts'/name)],cwd=ROOT,check=True)
    verify_firefox(ROOT)
    qt=Path(os.environ.get('FOLDERA_QT_SDK','C:/Qt/6.10.3/msvc2022_64')).resolve()
    bases={'repo':ROOT.resolve(),'python':Path(sys.base_prefix).resolve(),'qt':qt,'windows-crt':Path(os.environ['WINDIR']).resolve()/'System32'}
    provenance={}
    def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()
    def record(source,target):
        source=source.resolve();target=target.resolve()
        for kind,base in bases.items():
            if source.is_relative_to(base):
                provenance[target.relative_to(destination).as_posix()]={'base':kind,'path':source.relative_to(base).as_posix(),'sha256':digest(source)}
                return
        if source.name.lower() in ('dxcompiler.dll','dxil.dll'):
            provenance[target.relative_to(destination).as_posix()]={'base':'shader-sdk','path':str(source),'sha256':digest(source)}
            return
        raise RuntimeError('Unregistered deployment source: '+str(source))
    def copy(source,target):
        target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(source,target);record(source,target)
    def tree(source,target,skip=None):
        for file in sorted(source.rglob('*')):
            relative=file.relative_to(source)
            if '__pycache__' in relative.parts or file.suffix=='.pyc' or (skip and skip(relative)):continue
            if file.is_file():copy(file,target/relative)
    destination.mkdir(parents=True,exist_ok=True)
    binary=Path(state['library']);copy(binary,destination/'foldera_native.dll');copy(binary.with_name('foldera_cpp.exe'),destination/'Ripo.exe')
    deployment=subprocess.run([str(qt/'bin/windeployqt.exe'),'--json','--release','--no-compiler-runtime','--no-translations','--no-pdf','--no-pdfwidgets','--exclude-plugins','qpdf',str(destination/'Ripo.exe')],capture_output=True,text=True,encoding='utf-8',check=True)
    deployed_files=json.loads(deployment.stdout)['files']
    # ICU is an OS dependency in development. Do not shadow it with a different bundled ICU.
    (destination/'icuuc.dll').unlink(missing_ok=True)
    for driver in (destination/'sqldrivers').glob('*.dll'):
        if driver.name.lower()!='qsqlite.dll':driver.unlink()
    for entry in deployed_files:
        source=Path(entry['source']);file=Path(entry['target'])/source.name
        if not file.is_file():continue  # Excluded unused SQL drivers and the OS ICU.
        if digest(source)!=digest(file):raise RuntimeError('Qt deployment differs from source: '+str(file))
        record(source,file)
    # Headless checks must use the same Qt implementation, never a platform
    # startup failure that happens to leave a crash dialog process alive.
    copy(qt/'plugins/platforms/qoffscreen.dll',destination/'platforms/qoffscreen.dll')
    # Match the exact VC runtime loaded by the native development process.
    system=Path(os.environ['WINDIR'])/'System32'
    for pattern in ('msvcp140*.dll','vcruntime140*.dll','concrt140.dll'):
        for dll in system.glob(pattern):copy(dll,destination/dll.name)
    (destination/'qt.conf').write_text('[Paths]\nPrefix=.\nPlugins=.\n',encoding='utf-8')
    copy(ROOT/'build/cpp/deps/vips/libvips-42.dll',destination/'libvips-42.dll')
    deploy_python(destination,record)
    for name in ('launch.py','main.py'):copy(ROOT/name,destination/name)
    for name in ('run_cpp.py','browser_support.py','install_chrome_extension.py','i18n_runtime.py','external_process.py','reset_test_config.py','runtime_fingerprint.py','firefox_extension.py'):
        copy(ROOT/'scripts'/name,destination/'scripts'/name)
    copy(ROOT/'scripts/reset_config.bat',destination/'清除配置.bat')
    for code in ('zh-Hans','zh-Hant','en','ja','ko','es','fr','de','ru'):
        copy(ROOT/'cpp/resources/i18n'/(code+'.json'),destination/'cpp/resources/i18n'/(code+'.json'))
    copy(ROOT/'assets/foldera.ico',destination/'assets/foldera.ico')
    for relative in (ARTIFACT, PROVENANCE):copy(ROOT/relative,destination/relative)
    tree(ROOT/'chrome-extension',destination/'chrome-extension',lambda p:p.suffix=='.exe' or (p.parent.name=='native' and p.name.startswith('com.foldera.') and p.suffix=='.json'))
    host=ensure_host()
    copy(host,destination/'chrome-extension/native'/host.name)
    for name in ('LICENSE','NOTICE'):copy(ROOT/name,destination/name)
    copy(ROOT/'cpp/third_party/pillow/LICENSE',destination/'licenses/Pillow.txt')
    copy(ROOT/'licenses/qrcodegen.txt',destination/'licenses/qrcodegen.txt')
    tree(qt/'sbom',destination/'licenses/Qt-SBOM')
    copy(Path(sys.base_prefix)/'LICENSE.txt',destination/'licenses/Python.txt')
    for name in ('provenance.json','versions.json'):copy(ROOT/'build/cpp/deps/vips'/name,destination/'licenses'/('libvips-'+name))
    (destination/'ripo-package.json').write_text(json.dumps({'product':'Ripo','architecture':'windows-x64','revision':state['revision'],'tested':True,'runtime':'copied-development-environment','license':'MIT'},indent=2)+'\n',encoding='utf-8')
    (destination/'package-sources.json').write_text(json.dumps(provenance,indent=2)+'\n',encoding='utf-8')
    subprocess.run([sys.executable,str(ROOT/'scripts/verify_package_parity.py'),str(destination)],cwd=ROOT,check=True)
    files={p.relative_to(destination).as_posix():digest(p) for p in sorted(destination.rglob('*')) if p.is_file()}
    (destination/'package-files.json').write_text(json.dumps(files,indent=2)+'\n',encoding='utf-8')
    if source_revision()!=state['revision']:raise RuntimeError('Source changed while packaging')


def main(argv=None):
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination',type=Path,nargs='?',default=ROOT/'dist/Ripo')
    args=parser.parse_args(argv);destination=check_destination(args.destination,ROOT)
    manifest=ROOT/'build/cpp/current.json'
    state=json.loads(manifest.read_text(encoding='utf-8')) if manifest.exists() else {}
    if state.get('revision')!=source_revision() or not state.get('tested'):
        subprocess.run([sys.executable,str(ROOT/'scripts/build_cpp.py'),'--test'],cwd=ROOT,check=True)
        state=json.loads(manifest.read_text(encoding='utf-8'))
    if state.get('revision')!=source_revision() or not state.get('tested'):
        raise RuntimeError('Build and test current sources before packaging')
    destination.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.ripo-package-',dir=destination.parent) as temporary:
        staged=Path(temporary)/destination.name
        deploy(staged,state)
        installer=build_installer(staged,Path(temporary))
        publish(staged,installer,destination,ROOT)
    print('Verified package:',destination,flush=True)
    print('EXE installer:',destination.parent/'Ripo-Setup.exe',flush=True)
    return 0

if __name__=='__main__':raise SystemExit(main())
