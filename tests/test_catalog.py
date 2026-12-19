import json,os,shutil,sqlite3
from pathlib import Path
import pytest
from PIL import Image
from foldera.config import data_directory
from foldera.store import Catalog
from foldera.scanner import Indexer
from foldera.operations import rename_many,export_metadata,import_metadata


def scan(data,**kwargs):
    worker=Indexer(data,**kwargs)
    results=[]
    worker.completed.connect(results.append)
    worker.run()
    assert len(results)==1
    assert not results[0]['errors'],results
    return results[0]

@pytest.fixture
def library(tmp_path):
    source=tmp_path/'素材源'
    source.mkdir()
    (source/'empty folder').mkdir()
    (source/'sub').mkdir()
    Image.new('RGB',(300,200),'#d03d3d').save(source/'红色.png')
    Image.new('RGB',(180,260),'#324ac0').save(source/'sub'/'Blue.png')
    (source/'notes.txt').write_text('design reference',encoding='utf8')
    data=data_directory(tmp_path/'catalog')
    catalog=Catalog(data)
    root_id=catalog.add_root(source)
    scan(data)
    yield catalog,data,source,root_id
    catalog.close()


def test_non_owning_index_and_empty_folders(library):
    c,d,s,r=library
    assert len(c.assets())==3
    assert 'empty folder' in c.folder_paths(r)
    assert all(c.path_for(a).is_relative_to(s) for a in c.assets())
    assert not list(d.rglob('*.png'))
    assert len(list((d/'thumbs').glob('*.webp')))==2
    red=next(a for a in c.assets() if a['name']=='红色.png')
    assert (red['width'],red['height'])==(300,200)
    assert red['palette']


def test_metadata_persists_across_restart_and_rescan(library):
    c,d,s,r=library
    row=c.assets()[0]
    c.set_tags([row['id']],['灵感','UI','ui','100%'])
    c.update([row['id']],rating=5,favorite=1,note='想法',source='https://example.com')
    scan(d)
    reopened=Catalog(d)
    current=reopened.asset(row['id'])
    assert set(current['tags'])=={'100%','UI','灵感'}
    assert current['rating']==5 and current['favorite']==1 and current['note']=='想法'
    reopened.close()


def test_hide_restore_keeps_original(library):
    c,d,s,r=library
    row=c.assets()[0]
    before=c.path_for(row).read_bytes()
    c.update([row['id']],hidden=1)
    scan(d)
    assert len(c.assets())==2
    assert len(c.assets({'view':'removed'}))==1
    assert c.path_for(row).read_bytes()==before
    c.update([row['id']],hidden=0)
    assert len(c.assets())==3


def test_external_rename_preserves_metadata(library):
    c,d,s,r=library
    row=next(a for a in c.assets() if a['name']=='红色.png')
    c.set_tags([row['id']],['keep'])
    c.update([row['id']],rating=4)
    (s/'红色.png').rename(s/'sub'/'renamed.png')
    scan(d)
    changed=c.asset(row['id'])
    assert changed['rel_path']=='sub/renamed.png'
    assert changed['tags']==['keep'] and changed['rating']==4 and not changed['missing']
    assert len(c.assets())==3


def test_missing_and_returning(library):
    c,d,s,r=library
    row=next(a for a in c.assets() if a['name']=='notes.txt')
    path=c.path_for(row)
    raw=path.read_bytes()
    path.unlink()
    scan(d)
    assert c.asset(row['id'])['missing']==1
    assert len(c.assets({'view':'missing'}))==1
    path.write_bytes(raw)
    scan(d)
    assert c.asset(row['id'])['missing']==0


def test_changes_invalidate_hash_and_dimensions(library):
    c,d,s,r=library
    scan(d,hash_only=True)
    row=next(a for a in c.assets() if a['name']=='红色.png')
    assert row['fingerprint']
    Image.new('RGB',(310,240),'green').save(s/'红色.png')
    scan(d)
    updated=c.asset(row['id'])
    assert not updated['fingerprint']
    assert (updated['width'],updated['height'])==(310,240)


def test_duplicate_content(library):
    c,d,s,r=library
    shutil.copy2(s/'红色.png',s/'copy.png')
    scan(d)
    scan(d,hash_only=True)
    duplicates=c.assets({'view':'duplicates'})
    assert {a['name'] for a in duplicates}=={'红色.png','copy.png'}


def test_scopes_search_filters_and_literal_wildcards(library):
    c,d,s,r=library
    red=next(a for a in c.assets() if a['name']=='红色.png')
    c.set_tags([red['id']],['100%','poster'])
    c.update([red['id']],rating=4,note='quiet design')
    assert len(c.assets({'query':'100%'}))==1
    assert not c.assets({'query':'100_'})
    assert len(c.assets({'query':'design quiet','rating':4,'kind':'image'}))==1
    assert len(c.assets({'root_id':r,'folder':'sub'}))==1
    assert len(c.assets({'tags':['100%','poster']}))==1
    assert not c.assets({'tags':['poster','missing']})
    assert len(c.assets({'extension':'PNG','min_width':250}))==1
    assert len(c.assets({'view':'untagged'}))==2


def test_mapping_overlap_and_relink(library,tmp_path):
    c,d,s,r=library
    with pytest.raises(ValueError):c.add_root(s)
    with pytest.raises(ValueError):c.add_root(s/'sub')
    with pytest.raises(ValueError):c.add_root(s.parent)
    moved=tmp_path/'moved_source'
    s.rename(moved)
    c.relink_root(r,moved)
    scan(d)
    assert all(c.path_for(a).exists() for a in c.assets())


def test_atomic_batch_swap_and_conflicts(library):
    c,d,s,r=library
    (s/'a.txt').write_text('A')
    (s/'b.txt').write_text('B')
    scan(d)
    a=next(x for x in c.assets() if x['name']=='a.txt')
    b=next(x for x in c.assets() if x['name']=='b.txt')
    rename_many(c,[(a['id'],'b.txt'),(b['id'],'a.txt')])
    assert (s/'a.txt').read_text()=='B'
    assert (s/'b.txt').read_text()=='A'
    assert c.asset(a['id'])['name']=='b.txt'
    with pytest.raises(ValueError):rename_many(c,[(a['id'],'notes.txt')])
    with pytest.raises(ValueError):rename_many(c,[(a['id'],'CON.txt')])
    with pytest.raises(ValueError):rename_many(c,[(a['id'],'same.txt'),(b['id'],'same.txt')])
    assert (s/'notes.txt').read_text()=='design reference'


def test_batch_rollback_on_io_failure(library,monkeypatch):
    c,d,s,r=library
    row=next(a for a in c.assets() if a['name']=='notes.txt')
    original=Path.rename
    def fail(self,target):
        if Path(target).name=='blocked.txt':raise PermissionError('simulated failure')
        return original(self,target)
    monkeypatch.setattr(Path,'rename',fail)
    with pytest.raises(PermissionError):rename_many(c,[(row['id'],'blocked.txt')])
    assert (s/'notes.txt').exists()
    assert not list(s.glob('.foldera-rename-*'))
    assert c.asset(row['id'])['name']=='notes.txt'


def test_explicit_move_preserves_metadata_and_rejects_collisions(library):
    c,d,s,r=library
    row=next(a for a in c.assets() if a['name']=='红色.png')
    c.set_tags([row['id']],['keep'])
    assert c.move_assets([row['id']],s/'sub')==1
    assert not (s/'红色.png').exists() and (s/'sub'/'红色.png').exists()
    assert c.asset(row['id'])['tags']==['keep']
    with pytest.raises(ValueError):c.move_assets([row['id']],s.parent)
    shutil.copy2(s/'sub'/'红色.png',s/'红色.png')
    with pytest.raises(ValueError):c.move_assets([row['id']],s)


def test_export_import_metadata_and_backup(library,tmp_path):
    c,d,s,r=library
    row=c.assets()[0]
    c.set_tags([row['id']],['save'])
    c.update([row['id']],rating=3,note='saved')
    target=tmp_path/'metadata.json'
    export_metadata(c,c.assets(),target)
    export_metadata(c,c.assets(),tmp_path/'metadata.csv')
    c.set_tags([row['id']],[])
    c.update([row['id']],rating=0,note='')
    assert import_metadata(c,target)==(3,0)
    assert c.asset(row['id'])['note']=='saved'
    assert c.asset(row['id'])['tags']==['save']
    backup=tmp_path/'backup.sqlite3'
    c.backup(backup)
    db=sqlite3.connect(backup)
    assert db.execute('SELECT COUNT(*) FROM assets').fetchone()[0]==3
    db.close()
    invalid=json.loads(target.read_text('utf8'))
    invalid['assets'][0]['rating']=99
    target.write_text(json.dumps(invalid))
    with pytest.raises(ValueError):import_metadata(c,target)
    assert c.asset(row['id'])['rating']==3


def test_smart_collections_and_cancel(library):
    c,d,s,r=library
    c.save_collection('大图',{'min_width':300,'kind':'image'})
    collection=c.collections()[0]
    assert len(c.assets(collection['filters']))==1
    (s/'notes.txt').unlink()
    worker=Indexer(d)
    worker.cancel()
    worker.run()
    assert not next(a for a in c.assets() if a['name']=='notes.txt')['missing']


def test_case_only_external_rename_retains_identity(library):
    c,d,s,r=library
    row=next(a for a in c.assets() if a['name']=='notes.txt')
    c.set_tags([row['id']],['keep'])
    (s/'notes.txt').rename(s/'NOTES.txt')
    scan(d)
    updated=c.asset(row['id'])
    assert updated['name']=='NOTES.txt' and updated['tags']==['keep']
    assert not updated['missing'] and len(c.assets())==3
