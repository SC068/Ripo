"""Relocatable copy of the actual development interpreter and installed environment."""
import os,shutil,sys
from importlib import metadata
from pathlib import Path


# Exact CPython test suites; runtime modules such as unittest and doctest remain.
_STDLIB_TEST_DIRS=(
    ('Lib','test'),('Lib','ctypes','test'),('Lib','distutils','tests'),
    ('Lib','idlelib','idle_test'),('Lib','lib2to3','tests'),
    ('Lib','sqlite3','test'),('Lib','tkinter','test'),('Lib','unittest','test'),
)
def standard_library_test(relative):
    relative=Path(relative)
    parts=relative.parts
    if any(parts[:len(prefix)]==prefix for prefix in _STDLIB_TEST_DIRS):return True
    return (len(parts)==2 and parts[0]=='DLLs' and relative.suffix.lower()=='.pyd'
            and (relative.stem.startswith('_test') or relative.stem=='_ctypes_test'))


def runtime_dependency_files():
    """Copy complete declared runtime distributions, never unrelated developer tools.

    These are the same distributions imported in development. Files are copied
    unchanged from their installed RECORDs, including their transitive dependencies.
    """
    from packaging.requirements import Requirement
    root=Path(__file__).resolve().parents[1]
    pending=[Requirement(line.strip()) for line in (root/'requirements.txt').read_text(encoding='utf-8').splitlines()
             if line.strip() and not line.lstrip().startswith('#')]
    seen=set();files=set();environment=Path(sys.prefix).resolve()
    while pending:
        requirement=pending.pop();distribution=metadata.distribution(requirement.name)
        if distribution.version not in requirement.specifier:raise RuntimeError('Runtime dependency version mismatch: '+requirement.name)
        identity=distribution.metadata['Name'].lower().replace('_','-')
        if identity in seen:continue
        seen.add(identity)
        for dependency in distribution.requires or ():
            requirement=Requirement(dependency)
            if requirement.marker and not requirement.marker.evaluate({'extra':''}):continue
            installed=metadata.version(requirement.name)
            if installed not in requirement.specifier:raise RuntimeError('Runtime dependency version mismatch: '+requirement.name)
            pending.append(requirement)
        if not distribution.files:raise RuntimeError('Runtime dependency has no file manifest: '+distribution.metadata['Name'])
        for entry in distribution.files:
            source=Path(distribution.locate_file(entry)).resolve()
            if '__pycache__' in source.parts or source.suffix=='.pyc':continue
            if not source.is_relative_to(environment):raise RuntimeError('Runtime dependency outside environment: '+str(source))
            if not source.is_file():raise RuntimeError('Missing runtime dependency file: '+str(source))
            files.add(source)
    return [(source,Path('.venv')/source.relative_to(environment)) for source in sorted(files)]


def deploy_python(destination, record):
    base=Path(sys.base_prefix)
    environment=Path(sys.prefix)
    scripts=destination/'.venv/Scripts'
    def copy(source,target):
        target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copy2(source,target)
        record(source,target)
    def tree(source,target):
        for file in sorted(source.rglob('*')):
            relative=file.relative_to(source)
            if '__pycache__' in relative.parts or file.suffix=='.pyc' or standard_library_test(file.relative_to(base)):continue
            if file.is_file():copy(file,target/relative)
    for name in ('python.exe','pythonw.exe','python3.dll',f'python{sys.version_info.major}{sys.version_info.minor}.dll','vcruntime140.dll'):
        copy(base/name,scripts/name)
    # Copy runtime modules unchanged; omit only explicit CPython test suites and test extensions.
    for directory in (base/'Lib').iterdir():
        if directory.name in ('site-packages','__pycache__') or standard_library_test(directory.relative_to(base)):continue
        if directory.is_dir():tree(directory,scripts/'Lib'/directory.name)
        elif directory.suffix!='.pyc':copy(directory,scripts/'Lib'/directory.name)
    tree(base/'DLLs',scripts/'DLLs')
    if (base/'tcl').is_dir():tree(base/'tcl',scripts/'tcl')
    for source,relative in runtime_dependency_files():copy(source,destination/relative)
    # Omitting an absolute 'home' keeps standard CPython prefix discovery relocatable.
    # The local Scripts/Lib/os.py is the base landmark; site.py activates this venv exactly as in development.
    (destination/'.venv/pyvenv.cfg').write_text('include-system-site-packages = false\nversion = '+sys.version.split()[0]+'\n',encoding='utf-8')
