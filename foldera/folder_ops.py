"""Folder operations retain catalog IDs and validate all destinations before moving."""
import os
from pathlib import Path
from .config import canonical


def top_folders(paths):
    result=[]
    for rel in sorted(set(paths),key=lambda p:(len(Path(p).parts),p.casefold())):
        if not rel or rel=='.' or Path(rel).is_absolute() or '..' in Path(rel).parts:raise ValueError('文件夹路径无效。')
        if not any(rel==p or rel.startswith(p+'/') for p in result):result.append(rel)
    return result


def remap_colors(catalog,root_id,old,new):
    orders=catalog.folder_order(root_id)
    for rel,pos in orders.items():
        if rel==old or rel.startswith(old+'/'):
            catalog.db.execute('DELETE FROM folder_order WHERE root_id=? AND rel_path=?',(root_id,rel))
            catalog.db.execute('INSERT OR REPLACE INTO folder_order(root_id,rel_path,position) VALUES(?,?,?)',(root_id,new+rel[len(old):],pos))
    rows=catalog.db.execute('SELECT rel_path,color FROM folder_settings WHERE root_id=?',(root_id,)).fetchall()
    for row in rows:
        rel=row['rel_path']
        if rel==old or rel.startswith(old+'/'):
            catalog.db.execute('DELETE FROM folder_settings WHERE root_id=? AND rel_path=?',(root_id,rel))
            catalog.db.execute('INSERT OR REPLACE INTO folder_settings(root_id,rel_path,color) VALUES(?,?,?)',(root_id,new+rel[len(old):],row['color']))


def move_folders(catalog,root_id,paths,target=None,pairs=None):
    base=Path(next(r['path'] for r in catalog.roots() if r['id']==root_id)).resolve()
    if pairs is None:
        target=Path(target).resolve()
        if not target.is_relative_to(base) or not target.is_dir():raise ValueError('请选择当前素材库内的目标文件夹。')
        pairs=[(rel,(target/Path(rel).name).relative_to(base).as_posix()) for rel in top_folders(paths)]
    pairs=[(old,new) for old,new in pairs if canonical(base/old)!=canonical(base/new)]
    destinations=set()
    for old,new in pairs:
        src=(base/old).resolve();dst=(base/new).resolve()
        if not src.is_relative_to(base) or not dst.is_relative_to(base) or src==base or dst==base:raise ValueError('不能移动素材库根目录。')
        if not src.is_dir() or src.is_symlink():raise ValueError('原文件夹无法访问。')
        if dst.is_relative_to(src):raise ValueError('不能把文件夹移入自身或其子文件夹。')
        if dst.exists() or canonical(dst) in destinations:raise ValueError('目标位置已有同名文件夹：'+dst.name)
        if not dst.parent.is_dir():raise ValueError('目标文件夹无法访问。')
        destinations.add(canonical(dst))
    moved=[]
    try:
        with catalog.db:
            for old,new in pairs:
                (base/old).rename(base/new);moved.append((old,new))
                for row in catalog.db.execute('SELECT id,rel_path FROM assets WHERE root_id=?',(root_id,)).fetchall():
                    if row['rel_path'].startswith(old+'/'):catalog.db.execute('UPDATE assets SET rel_path=? WHERE id=?',(new+row['rel_path'][len(old):],row['id']))
                for row in catalog.db.execute('SELECT rel_path FROM folders WHERE root_id=?',(root_id,)).fetchall():
                    rel=row['rel_path']
                    if rel==old or rel.startswith(old+'/'):
                        catalog.db.execute('DELETE FROM folders WHERE root_id=? AND rel_path=?',(root_id,rel));catalog.db.execute('INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)',(root_id,new+rel[len(old):]))
                remap_colors(catalog,root_id,old,new)
    except Exception:
        for old,new in reversed(moved):(base/new).rename(base/old)
        raise
    return {'pairs':pairs,'count':len(pairs)}


def recycle_paths(paths):
    import ctypes
    from ctypes import wintypes
    class FileOperation(ctypes.Structure):
        _fields_=[('hwnd',wintypes.HWND),('wFunc',wintypes.UINT),('pFrom',wintypes.LPCWSTR),('pTo',wintypes.LPCWSTR),('fFlags',ctypes.c_ushort),('fAnyOperationsAborted',wintypes.BOOL),('hNameMappings',ctypes.c_void_p),('lpszProgressTitle',wintypes.LPCWSTR)]
    names=ctypes.create_unicode_buffer('\0'.join(str(Path(p).resolve()) for p in paths)+'\0\0')
    operation=FileOperation();operation.wFunc=3;operation.pFrom=ctypes.cast(names,wintypes.LPCWSTR);operation.fFlags=0x40|0x10|0x400
    shell=ctypes.windll.shell32;shell.SHFileOperationW.argtypes=[ctypes.POINTER(FileOperation)];shell.SHFileOperationW.restype=ctypes.c_int
    result=shell.SHFileOperationW(ctypes.byref(operation))
    if result or operation.fAnyOperationsAborted:raise OSError('文件夹未全部移入回收站，请检查文件是否被其他程序占用。')


def delete_folders(catalog,root_id,paths):
    base=Path(next(r['path'] for r in catalog.roots() if r['id']==root_id)).resolve();rels=top_folders(paths)
    for rel in rels:
        path=base/rel
        if not path.resolve().is_relative_to(base) or path.resolve()==base or path.is_symlink() or not path.is_dir():raise ValueError('不能删除库根目录、链接或无法访问的文件夹。')
    error=None
    try:recycle_paths([base/rel for rel in rels])
    except OSError as exc:error=exc
    removed=[rel for rel in rels if not (base/rel).exists()]
    with catalog.db:
        for rel in removed:
            for row in catalog.db.execute('SELECT id,rel_path FROM assets WHERE root_id=?',(root_id,)).fetchall():
                if row['rel_path'].startswith(rel+'/'):catalog.db.execute('DELETE FROM assets WHERE id=?',(row['id'],))
            for table in ('folders','folder_settings','folder_order'):
                for row in catalog.db.execute('SELECT rel_path FROM '+table+' WHERE root_id=?',(root_id,)).fetchall():
                    path=row['rel_path']
                    if path==rel or path.startswith(rel+'/'):catalog.db.execute('DELETE FROM '+table+' WHERE root_id=? AND rel_path=?',(root_id,path))
    if error:raise error
    if len(removed)!=len(rels):raise OSError('部分文件夹仍在原位置，未删除其索引。')
    return {'count':len(removed),'paths':removed}
