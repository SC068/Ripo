"""Reuse the current catalog process, including while it is hidden in the tray."""
import ctypes
import hashlib
import json
import sys
import time

from PySide6.QtNetwork import QLocalServer,QLocalSocket


def channel_for(data):
    return 'Foldera-'+hashlib.sha256(str(data.resolve()).lower().encode()).hexdigest()[:20]


def notify_running(data,mapping=None,background=False):
    from .native import notify_instance
    native=notify_instance(channel_for(data),data,mapping,background)
    if native is not None:return native
    socket=QLocalSocket()
    socket.connectToServer(channel_for(data))
    if not socket.waitForConnected(200):return False
    try:
        if sys.platform=='win32' and not background:
            try:
                pid=int((data/'application.lock').read_text(encoding='utf-8').splitlines()[0])
                ctypes.windll.user32.AllowSetForegroundWindow(pid)
            except (OSError,ValueError,IndexError):pass
        message={'action':'ping' if background and not mapping else 'activate','library':mapping}
        socket.write((json.dumps(message,ensure_ascii=False)+'\n').encode('utf-8'))
        socket.flush()
        return not socket.bytesToWrite() or socket.waitForBytesWritten(500)
    finally:
        socket.disconnectFromServer()


def acquire_or_activate(lock,data,mapping=None,background=False,timeout=10):
    from .native import acquire_instance
    native=acquire_instance(lock,channel_for(data),data,mapping,background,timeout)
    if native is not None:return native
    if lock.tryLock(100):return True
    # The first process may still be building its window and IPC server.
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        if notify_running(data,mapping,background):return False
        if lock.tryLock(0):return True
        time.sleep(.05)
    raise RuntimeError('Ripo正在启动或暂时无法响应，请稍后再次打开。')


def create_server(window,data,parent):
    channel=channel_for(data)
    QLocalServer.removeServer(channel)
    from .native import create_server as native_server
    def activate(message):
        if message.get("action")=="activate":
            window.restore_from_tray()
            if message.get("library"):window.add_mapping(message["library"])
        return {"ok":True}
    native=native_server(parent,channel,activate)
    if native is not None:
        native.setProperty("foldera.max_request",65536)
        if not native.isListening():raise RuntimeError("Ripo窗口唤醒通道启动失败："+native.errorString())
        return native
    server=QLocalServer(parent)
    server.setSocketOptions(QLocalServer.SocketOption.UserAccessOption)
    if not server.listen(channel):raise RuntimeError('Ripo窗口唤醒通道启动失败：'+server.errorString())
    def connection():
        client=server.nextPendingConnection();buffer=bytearray()
        def receive():
            try:
                buffer.extend(bytes(client.readAll()))
                if len(buffer)>65536:client.abort();return
                try:message=json.loads(buffer.decode('utf-8'))
                except (ValueError,UnicodeDecodeError):return
                if message.get('action')=='activate':
                    window.restore_from_tray()
                    if message.get('library'):window.add_mapping(message['library'])
                client.write(b'{"ok":true}\n');client.flush()
            except RuntimeError:pass
            client.disconnectFromServer()
        client.readyRead.connect(receive)
        client.disconnected.connect(client.deleteLater)
        if client.bytesAvailable():receive()
    server.newConnection.connect(connection)
    return server
