from foldera.browser_bridge import BrowserBridge
from test_ux import ux,wait_idle


def test_current_only_status_never_reads_all_folders(ux,monkeypatch):
    w,base,tmp=ux;bridge=BrowserBridge(w)
    w.filters['folder']='Editorial'
    with w.catalog.db:
        w.catalog.db.execute('INSERT OR REPLACE INTO folder_settings(root_id,rel_path,color) VALUES(?,?,?)',(w.active_library_id,'Editorial','#ff6600'))
    def forbidden(*args):raise AssertionError('must not enumerate library folders')
    monkeypatch.setattr(w.catalog,'folder_paths',forbidden)
    statements=[];w.catalog.db.set_trace_callback(statements.append)
    try:
        status=bridge.handle({'action':'status','current_only':True})
        assert status['current_folder']=='Editorial' and status['folders']==[]
        assert status['folder_colors']=={'Editorial':'#ff6600'}
    finally:
        w.catalog.db.set_trace_callback(None);bridge.server.close()


def test_browser_bridge_targets_and_import_preserve_current_scope(ux):
    w,base,tmp=ux;bridge=BrowserBridge(w);root_id=w.active_library_id
    status=bridge.handle({'action':'status'});assert status['library']['id']==root_id
    assert any(row['relative']=='Editorial' for row in status['folders'])
    file=base/'asset0.png';result=bridge.handle({'action':'files-added','files':[{'path':str(file),'url':'https://example.test/reference','title':'Design reference'}]})
    assert result['indexed'];wait_idle(w)
    row=next(r for r in w.catalog.assets({'root_id':root_id}) if r['name']=='asset0.png')
    assert row['source']=='https://example.test/reference' and row['note']=='Design reference'
    assert w.active_library_id==root_id and not w.filters.get('folder')
    result=bridge.handle({'action':'files-added','files':[{'path':str(tmp/'outside.png')}]});assert not result['indexed']


def test_browser_bridge_rejects_stale_library_metadata(ux):
    w,base,tmp=ux;bridge=BrowserBridge(w)
    result=bridge.handle({'action':'files-added','library_id':w.active_library_id+1,
                          'files':[{'path':str(base/'asset0.png'),'url':'https://wrong-library.test'}]})
    assert not result['indexed']
    assert not next(row for row in w.catalog.assets({'root_id':w.active_library_id}) if row['name']=='asset0.png')['source']
    bridge.server.close()
