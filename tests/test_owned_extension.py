"""The native host must collect into an owned library without physical category directories."""
import base64
from importlib.util import spec_from_file_location, module_from_spec
from io import BytesIO
from pathlib import Path
from PIL import Image
import pytest
_spec=spec_from_file_location("owned_chrome_host",Path(__file__).resolve().parents[1]/"chrome-extension/native/native_host.py")
host=module_from_spec(_spec);_spec.loader.exec_module(host)

def request():
    data=BytesIO();Image.new("RGB",(16,9),"red").save(data,"PNG")
    return {"libraryId":42,"folder":"Art/Editorial","image":{"data":"data:image/png;base64,"+base64.b64encode(data.getvalue()).decode(),"src":"https://example.org/ref.png","title":"Reference","pageUrl":"https://example.org/work"}}

def test_virtual_folder_collection_and_metadata(tmp_path,monkeypatch):
    state={"ok":True,"library":{"id":42,"path":str(tmp_path),"name":"Owned","managed":1},"current_folder":"Art/Editorial","folders":[{"relative":"Art/Editorial"}]}
    messages=[]
    monkeypatch.setattr(host,"status",lambda:state)
    def bridge(message):
        messages.append(message)
        return state if message["action"]=="status" else {"ok":True,"indexed":True,"files":[{"path":str(tmp_path/"images/final.png")}]}
    monkeypatch.setattr(host,"bridge",bridge)
    result=host.save(request())
    assert result["ok"] and result["indexed"]
    assert not (tmp_path/"Art").exists()
    saved=Path(result["path"])
    assert saved==tmp_path/"images/final.png"
    assert list((tmp_path/".inbox").glob("*.png"))
    message=messages[-1]
    assert message["library_id"]==42
    assert message["files"][0]["logical"]=="Art/Editorial/ref.png"
    assert message["files"][0]["url"]=="https://example.org/work"
    assert message["files"][0]["title"]=="Reference"

def test_removed_virtual_target_writes_nothing(tmp_path,monkeypatch):
    state={"ok":True,"library":{"id":42,"path":str(tmp_path),"managed":1},"folders":[]}
    monkeypatch.setattr(host,"status",lambda:state)
    monkeypatch.setattr(host,"bridge",lambda _:state)
    with pytest.raises(ValueError,match="目标文件夹"):host.save(request())
    assert not (tmp_path/".inbox").exists()

def test_library_switch_cleans_staging_file(tmp_path,monkeypatch):
    state={"ok":True,"library":{"id":42,"path":str(tmp_path),"managed":1},"folders":[{"relative":"Art/Editorial"}]}
    monkeypatch.setattr(host,"status",lambda:state)
    monkeypatch.setattr(host,"bridge",lambda msg:state if msg["action"]=="status" else {"ok":True,"indexed":False})
    with pytest.raises(ValueError,match="素材库已改变"):host.save(request())
    assert not list((tmp_path/".inbox").glob("*"))


def test_success_waits_for_final_index_receipt(tmp_path,monkeypatch):
    state={"ok":True,"library":{"id":42,"path":str(tmp_path),"managed":1},"folders":[{"relative":"Art/Editorial"}]}
    requests=[]
    monkeypatch.setattr(host,"status",lambda:state)
    monkeypatch.setattr(host.time,"sleep",lambda _:None)
    def bridge(message):
        requests.append(message)
        if message["action"]=="status":return state
        if message["action"]=="files-added":return {"ok":True,"queued":True,"indexed":False,"ticket":"job"}
        return {"ok":True,"queued":False,"indexed":True,"files":[{"path":str(tmp_path/"images/owned.png")}]}
    monkeypatch.setattr(host,"bridge",bridge)
    result=host.save(request())
    assert result["path"]==str(tmp_path/"images/owned.png")
    assert requests[-1]=={"action":"files-status","ticket":"job"}

def test_failed_index_receipt_keeps_inbox_for_recovery(tmp_path,monkeypatch):
    state={"ok":True,"library":{"id":42,"path":str(tmp_path),"managed":1},"folders":[{"relative":"Art/Editorial"}]}
    monkeypatch.setattr(host,"status",lambda:state)
    monkeypatch.setattr(host.time,"sleep",lambda _:None)
    def bridge(message):
        if message["action"]=="status":return state
        if message["action"]=="files-added":return {"ok":True,"queued":True,"ticket":"job"}
        return {"ok":True,"queued":False,"indexed":False,"failed":[{"error":"disk full"}]}
    monkeypatch.setattr(host,"bridge",bridge)
    with pytest.raises(ValueError,match="disk full"):host.save(request())
    assert len(list((tmp_path/".inbox").glob("*.png")))==1
