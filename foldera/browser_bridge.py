"""Local-user IPC for the companion browser; no network listener."""
import json,hashlib,time
from pathlib import Path
from PySide6.QtCore import QObject
from PySide6.QtNetwork import QLocalServer
from .config import kind_for
from .scanner import image_metadata

SERVER_NAME='FolderaBrowserBridge-v1'
class BrowserBridge(QObject):
    def __init__(self,window):
        super().__init__(window);self.window=window
        from .native import create_server
        self.server=create_server(self,SERVER_NAME,self.handle)
        if self.server is not None:
            window.closed.connect(self.server.close)
            return
        self.server=QLocalServer(self)
        self.server.setSocketOptions(QLocalServer.SocketOption.UserAccessOption)
        self.server.newConnection.connect(self.connect_client);self.server.listen(SERVER_NAME)
        window.closed.connect(self.server.close)
    def connect_client(self):
        socket=self.server.nextPendingConnection();buffer=bytearray()
        def receive():
            buffer.extend(bytes(socket.readAll()))
            if len(buffer)>524288:socket.abort();return
            if b'\n' not in buffer:return
            try:
                request=json.loads(buffer.split(b'\n',1)[0]);response=self.handle(request)
            except Exception as exc:response={'ok':False,'error':str(exc)}
            socket.write((json.dumps(response,ensure_ascii=False)+'\n').encode());socket.flush();socket.disconnectFromServer()
        socket.readyRead.connect(receive);socket.disconnected.connect(socket.deleteLater)
        if socket.bytesAvailable():receive()
    def handle(self,request):
        w=self.window;library=w.current_library()
        if request.get('action')=='status':
            folders=[]
            colors={r['rel_path']:r['color'] for r in w.catalog.db.execute('SELECT rel_path,color FROM folder_settings WHERE root_id=?',(library['id'],))} if library else {}
            if library and not request.get('current_only'):
                folders=[{'name':Path(rel).name,'relative':rel,'path':str(Path(library['path'])/rel),'color':colors.get(rel,'')} for rel in w.catalog.folder_paths(library['id'])]
            return {'ok':True,'library':library,'folders':folders,'folder_colors':colors,'current_folder':w.filters.get('folder','') or ''}
        if request.get('action')!='files-added':raise ValueError('不支持的请求')
        if request.get('library_id') is not None and (not library or request['library_id']!=library['id']):
            return {'ok':True,'indexed':False}
        files=request.get('files',[])
        if not isinstance(files,list) or len(files)>100:raise ValueError('文件列表无效')
        accepted=[]
        if library:
            base=Path(library['path']).resolve()
            for entry in files:
                p=Path(entry['path']).resolve()
                if p.is_file() and p.is_relative_to(base):accepted.append((p,str(entry.get('url',''))[:16384],str(entry.get('title',''))[:2000]))
        if accepted:
            root_id=library['id'];data=w.data_dir
            def operation(catalog):
                for p,url,title in accepted:
                    stat=p.stat();rel=p.relative_to(base).as_posix();kind=kind_for(p.suffix)
                    key=hashlib.sha256(f'{root_id}/{rel}/{stat.st_mtime_ns}/{stat.st_size}'.encode()).hexdigest()+'.webp'
                    width,height,palette,thumb=image_metadata(p,data/'thumbs'/key,kind)
                    rgb=tuple(int(palette[0][i:i+2],16) for i in (1,3,5)) if palette else (-1,-1,-1)
                    values=(root_id,rel,p.name,p.suffix.lstrip('.').lower(),kind,stat.st_size,stat.st_mtime_ns,time.time(),width,height,json.dumps(palette),*rgb,thumb,f'{stat.st_dev}:{stat.st_ino}',url,title)
                    with catalog.db:
                        catalog.db.execute('INSERT INTO assets(root_id,rel_path,name,ext,kind,size,mtime_ns,added,width,height,palette,red,green,blue,thumb,identity,source,note) VALUES('+','.join('?' for _ in values)+') ON CONFLICT(root_id,rel_path) DO UPDATE SET source=excluded.source,note=excluded.note',values)
                return len(accepted)
            w.run_file_task(operation,lambda count:w.notify(f'已从浏览器收集 {count} 张图片'),'接收浏览器图片',root_id)
        return {'ok':True,'indexed':bool(accepted)}
