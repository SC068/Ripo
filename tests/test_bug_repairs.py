"""Isolated regressions for migration integrity, verification caching and the compatibility binding."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
import pytest

ROOT = Path(__file__).resolve().parents[1]
def load(name, path):
    spec=importlib.util.spec_from_file_location(name, ROOT/path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module

@pytest.fixture
def migration(tmp_path):
    module=load('bug_migration','scripts/migrate_managed_library.py')
    data=tmp_path/'data';data.mkdir();base=tmp_path/'library';base.mkdir();source=base/'a.txt';source.write_bytes(b'original')
    db=sqlite3.connect(data/'catalog.sqlite3')
    db.executescript('CREATE TABLE roots(id INTEGER PRIMARY KEY,path TEXT,name TEXT,managed INTEGER DEFAULT 0);CREATE TABLE assets(id INTEGER PRIMARY KEY,root_id INTEGER,rel_path TEXT,name TEXT,ext TEXT,kind TEXT,size INTEGER,mtime_ns INTEGER,rating INTEGER,favorite INTEGER,note TEXT,source TEXT,hidden INTEGER,missing INTEGER,palette TEXT,width INTEGER,height INTEGER,identity TEXT,fingerprint TEXT);CREATE TABLE tags(id INTEGER,name TEXT);CREATE TABLE asset_tags(asset_id INTEGER,tag_id INTEGER);CREATE TABLE folders(root_id INTEGER,rel_path TEXT);CREATE TABLE folder_settings(root_id INTEGER,rel_path TEXT,color TEXT);CREATE TABLE folder_order(root_id INTEGER,rel_path TEXT,position INTEGER);CREATE TABLE collections(library_id INTEGER);')
    db.execute('INSERT INTO roots(id,path,name) VALUES(1,?,?)',(str(base),'library'))
    db.execute('INSERT INTO assets(id,root_id,rel_path,name,ext,kind,size,mtime_ns,rating,favorite,note,source,hidden,missing,palette,width,height) VALUES(1,1,?,?,?,?,?,?,0,0,?,?,0,0,?,0,0)',('a.txt','a.txt','txt','text',source.stat().st_size,source.stat().st_mtime_ns,'','','[]'))
    db.commit();db.close()
    with contextlib.redirect_stdout(io.StringIO()):module.prepare(data,1)
    return module,data,base,base.with_name('library.foldera-staging')

def test_apply_rejects_corrupt_staged_copy_before_swapping(migration):
    module,data,base,stage=migration
    copied=next((stage/'images').iterdir());copied.write_bytes(b'corrupt!')
    with pytest.raises(RuntimeError,match='Staged file changed'):module.apply(data,1)
    assert (base/'a.txt').read_bytes()==b'original'
    assert not list(base.parent.glob('library.before-owned-*'))

def test_resume_replaces_damaged_copy_then_apply_preserves_original(migration):
    module,data,base,stage=migration
    next((stage/'images').iterdir()).write_bytes(b'corrupt!')
    with contextlib.redirect_stdout(io.StringIO()):module.prepare(data,1)
    assert next((stage/'images').iterdir()).read_bytes()==b'original'
    with contextlib.redirect_stdout(io.StringIO()):module.apply(data,1)
    receipt=json.loads((base/'migration.json').read_text())
    assert receipt['status']=='applied'
    assert next((base/'images').iterdir()).read_bytes()==b'original'
    assert (Path(receipt['backup'])/'a.txt').read_bytes()==b'original'

def test_test_and_fixture_changes_invalidate_tested_revision(tmp_path,monkeypatch):
    from scripts import build_cpp as module
    monkeypatch.setattr(module,'ROOT',tmp_path)
    tests=tmp_path/'cpp/tests';tests.mkdir(parents=True);test=tests/'test.cpp';test.write_text('before')
    first=module.source_revision();test.write_text('after');second=module.source_revision()
    assert first!=second
    fixture=tests/'fixture.bin';fixture.write_bytes(b'new input')
    assert module.source_revision()!=second

@pytest.mark.parametrize('native',['0','1'])
def test_python_catalog_initializes_compatible_schema(tmp_path,native):
    if native=='1' and not (ROOT/'build/cpp/current.json').is_file():pytest.skip('native build required')
    script='''from pathlib import Path
import sys
from PySide6.QtWidgets import QApplication
app=QApplication([])
from foldera.store import Catalog
from foldera.native import status
base=Path(sys.argv[1]);data=base/'data';data.mkdir();library=base/'library';library.mkdir()
c=Catalog(data)
if sys.argv[2]=='1':assert status()['enabled'],status()
root,_=c.open_library(library)
assert root and len(c.roots())==1
c.close()
'''
    env=dict(os.environ,QT_QPA_PLATFORM='offscreen',FOLDERA_NATIVE=native)
    result=subprocess.run([sys.executable,'-c',script,str(tmp_path),native],cwd=ROOT,env=env,capture_output=True,text=True,timeout=30)
    assert result.returncode==0,result.stdout+result.stderr
