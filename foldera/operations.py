import csv
import json
import os
import subprocess
import uuid
from pathlib import Path
from PySide6.QtCore import Qt
from PySide6.QtGui import QUndoCommand
from PySide6.QtWidgets import (QDialog,QVBoxLayout,QHBoxLayout,QLabel,QLineEdit,QComboBox,QDialogButtonBox,QTableWidget,QTableWidgetItem,QHeaderView,QSpinBox,QFormLayout,QCheckBox,QMessageBox)
from .config import canonical,human_size


def reveal_file(path):
    path=Path(path)
    if os.name=="nt":
        subprocess.Popen(["explorer.exe","/select,",str(path)],creationflags=subprocess.CREATE_NO_WINDOW)
    else:
        from PySide6.QtGui import QDesktopServices
        from PySide6.QtCore import QUrl
        QDesktopServices.openUrl(QUrl.fromLocalFile(str(path.parent)))


def validate_filename(name):
    if not name or len(name)>240 or name in {".",".."} or any(c in name for c in '<>:"/\\|?*') or name.rstrip(". ")!=name or any(ord(c)<32 for c in name):
        raise ValueError("文件名为空、过长或含有非法字符："+name)
    if name.split('.')[0].upper() in {"CON","PRN","AUX","NUL",*[f"COM{i}" for i in range(1,10)],*[f"LPT{i}" for i in range(1,10)]}:
        raise ValueError("Windows 保留名称："+name)


def rename_many(catalog,changes):
    """Preflight, then two-phase rename; rollback on any failed operation."""
    plan=[]
    old_paths=set()
    dest_paths=set()
    for asset_id,name in changes:
        validate_filename(name)
        row=catalog.asset(asset_id)
        src=catalog.path_for(row)
        if not src or not src.is_file():
            raise ValueError("原文件不存在："+str(src))
        dst=src.with_name(name)
        if str(src)==str(dst):
            continue
        key=canonical(dst)
        if key in dest_paths:
            raise ValueError("生成了重复名称："+name)
        dest_paths.add(key)
        old_paths.add(canonical(src))
        stage=src.with_name(".foldera-rename-"+uuid.uuid4().hex+src.suffix)
        plan.append({"id":asset_id,"src":src,"dst":dst,"stage":stage,"root":Path(row["root_path"]),"at":"src"})
    for item in plan:
        if item["dst"].exists() and canonical(item["dst"]) not in old_paths:
            raise ValueError("目标文件已存在："+item["dst"].name)
    try:
        for item in plan:
            item["src"].rename(item["stage"])
            item["at"]="stage"
        for item in plan:
            item["stage"].rename(item["dst"])
            item["at"]="dst"
        with catalog.db:
            # Temporarily free UNIQUE(root_id,rel_path) keys to allow swaps.
            for item in plan:
                catalog.db.execute("UPDATE assets SET rel_path=? WHERE id=?",(".foldera-pending/"+uuid.uuid4().hex,item["id"]))
            for item in plan:
                catalog.db.execute("UPDATE assets SET rel_path=?,name=?,mtime_ns=? WHERE id=?",(item["dst"].relative_to(item["root"]).as_posix(),item["dst"].name,item["dst"].stat().st_mtime_ns,item["id"]))
    except Exception:
        # First vacate destinations, then restore originals (including name swaps).
        for item in plan:
            if item["at"]=="dst":
                item["dst"].rename(item["stage"])
                item["at"]="stage"
        for item in plan:
            if item["at"]=="stage":
                item["stage"].rename(item["src"])
        raise
    return len(plan)


class MetadataCommand(QUndoCommand):
    def __init__(self,catalog,before,after,refresh,text):
        super().__init__(text)
        self.catalog=catalog
        self.before=before
        self.after=after
        self.refresh=refresh
        self.first=True

    def undo(self):
        self.catalog.restore_metadata(self.before)
        self.refresh()

    def redo(self):
        if self.first:
            self.first=False
        else:
            self.catalog.restore_metadata(self.after)
        self.refresh()


class TagDialog(QDialog):
    def __init__(self,names,count,parent=None):
        super().__init__(parent)
        self.setWindowTitle("批量编辑标签")
        self.setMinimumWidth(440)
        layout=QVBoxLayout(self)
        layout.addWidget(QLabel(f"为 {count} 个素材编辑标签"))
        self.mode=QComboBox()
        self.mode.addItem("添加到现有标签","add")
        self.mode.addItem("移除指定标签","remove")
        self.mode.addItem("替换所有标签","replace")
        layout.addWidget(self.mode)
        self.input=QLineEdit()
        self.input.setPlaceholderText("输入标签，以逗号或中文逗号分隔")
        from PySide6.QtWidgets import QCompleter
        complete=QCompleter(names,self.input)
        complete.setCaseSensitivity(Qt.CaseSensitivity.CaseInsensitive)
        self.input.setCompleter(complete)
        layout.addWidget(self.input)
        hint=QLabel("标签只写入本地索引，不改动原文件。")
        hint.setObjectName("muted")
        layout.addWidget(hint)
        buttons=QDialogButtonBox(QDialogButtonBox.StandardButton.Ok|QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QDialogButtonBox.StandardButton.Ok).setText("应用")
        buttons.button(QDialogButtonBox.StandardButton.Cancel).setText("取消")
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        layout.addWidget(buttons)

    def tags(self):
        return list(dict.fromkeys(x.strip() for x in self.input.text().replace("，",",").split(",") if x.strip()))


class BatchRenameDialog(QDialog):
    def __init__(self,rows,parent=None):
        super().__init__(parent)
        self.rows=rows
        self.setWindowTitle("批量重命名原文件")
        self.resize(760,510)
        layout=QVBoxLayout(self)
        hint=QLabel("此操作会修改磁盘上的文件名。请先检查下方预览；文件扩展名自动保留。")
        hint.setWordWrap(True)
        layout.addWidget(hint)
        form=QFormLayout()
        self.pattern=QLineEdit("{name}_{n:03d}")
        self.pattern.setPlaceholderText("{name} 原名称 · {n} 序号 · 例如 灵感_{n:03d}")
        self.start=QSpinBox()
        self.start.setRange(0,999999)
        self.start.setValue(1)
        self.replace_from=QLineEdit()
        self.replace_to=QLineEdit()
        form.addRow("名称模板",self.pattern)
        form.addRow("起始序号",self.start)
        form.addRow("查找原名称中的文字",self.replace_from)
        form.addRow("替换为",self.replace_to)
        layout.addLayout(form)
        self.table=QTableWidget(len(rows),2)
        self.table.setHorizontalHeaderLabels(["当前名称","新名称"])
        self.table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.Stretch)
        self.table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        layout.addWidget(self.table,1)
        self.error=QLabel()
        self.error.setStyleSheet("color:#e3a17c;")
        layout.addWidget(self.error)
        self.buttons=QDialogButtonBox(QDialogButtonBox.StandardButton.Ok|QDialogButtonBox.StandardButton.Cancel)
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setText("重命名原文件")
        self.buttons.button(QDialogButtonBox.StandardButton.Cancel).setText("取消")
        self.buttons.accepted.connect(self.accept)
        self.buttons.rejected.connect(self.reject)
        layout.addWidget(self.buttons)
        for widget in (self.pattern,self.replace_from,self.replace_to):
            widget.textChanged.connect(self.update_preview)
        self.start.valueChanged.connect(self.update_preview)
        self.update_preview()

    def update_preview(self):
        self.changes=[]
        error=""
        for i,row in enumerate(self.rows):
            self.table.setItem(i,0,QTableWidgetItem(row["name"]))
            try:
                original=Path(row["name"])
                stem=original.stem
                if self.replace_from.text():
                    stem=stem.replace(self.replace_from.text(),self.replace_to.text())
                name=self.pattern.text().format(name=stem,n=self.start.value()+i,ext=original.suffix.lstrip('.'))+original.suffix
                validate_filename(name)
                self.changes.append((row["id"],name))
                self.table.setItem(i,1,QTableWidgetItem(name))
            except (ValueError,KeyError,IndexError,AttributeError) as exc:
                error=str(exc)
                self.table.setItem(i,1,QTableWidgetItem("无效模板"))
        destinations=[canonical(Path(r["root_path"])/Path(r["rel_path"]).parent/name) for r,(_,name) in zip(self.rows,self.changes)]
        if len(destinations)!=len(set(destinations)):
            error="新名称重复，请在模板中加入 {n} 序号。"
        self.error.setText(error)
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setEnabled(not error and len(self.changes)==len(self.rows))


class PreferencesDialog(QDialog):
    def __init__(self,settings,data_dir,parent=None):
        super().__init__(parent)
        self.setWindowTitle("偏好设置")
        self.resize(480,350)
        layout=QVBoxLayout(self)
        form=QFormLayout()
        self.theme=QComboBox()
        self.theme.addItem("深色","dark")
        self.theme.addItem("浅色","light")
        self.theme.setCurrentIndex(1 if settings.value("theme","dark")=="light" else 0)
        self.auto=QCheckBox("自动检测映射目录的文件变化")
        self.auto.setChecked(settings.value("auto_scan",True,type=bool))
        self.interval=QSpinBox()
        self.interval.setRange(15,3600)
        self.interval.setSuffix(" 秒")
        self.interval.setValue(settings.value("scan_interval",60,type=int))
        self.crop=QCheckBox("填充缩略图（可能裁切显示边缘）")
        self.crop.setChecked(settings.value("crop",False,type=bool))
        form.addRow("外观",self.theme)
        form.addRow("同步",self.auto)
        form.addRow("完整检查间隔",self.interval)
        form.addRow("缩略图",self.crop)
        layout.addLayout(form)
        label=QLabel("索引与缩略图位置：\n"+str(data_dir)+"\n\nRipo不托管原文件。移除素材只影响索引；重命名、移动和导出均由你明确执行。")
        label.setObjectName("muted")
        label.setWordWrap(True)
        label.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        layout.addWidget(label)
        layout.addStretch()
        buttons=QDialogButtonBox(QDialogButtonBox.StandardButton.Ok|QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QDialogButtonBox.StandardButton.Ok).setText("保存")
        buttons.button(QDialogButtonBox.StandardButton.Cancel).setText("取消")
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        layout.addWidget(buttons)


def export_metadata(catalog,rows,destination):
    if Path(destination).suffix.lower()==".csv":
        with open(destination,"w",encoding="utf-8-sig",newline="") as stream:
            writer=csv.writer(stream)
            writer.writerow(["文件名","路径","类型","大小","宽","高","标签","评分","收藏","备注","来源"])
            for r in rows:
                writer.writerow([r["name"],str(catalog.path_for(r)),r["ext"],r["size"],r["width"],r["height"],"; ".join(r["tags"]),r["rating"],r["favorite"],r["note"],r["source"]])
    else:
        items=[{"path":str(catalog.path_for(r)),"root_name":r["root_name"],"rel_path":r["rel_path"],**{k:r[k] for k in ("tags","rating","favorite","note","source","hidden")}} for r in rows]
        Path(destination).write_text(json.dumps({"format":"foldera-metadata","version":1,"assets":items},ensure_ascii=False,indent=2),encoding="utf-8")


def import_metadata(catalog,filename,root_id=None):
    content=json.loads(Path(filename).read_text(encoding="utf-8-sig"))
    if not isinstance(content,dict) or content.get("format")!="foldera-metadata" or content.get("version")!=1 or not isinstance(content.get("assets"),list):
        raise ValueError("不是受支持的 Ripo 元数据文件。")
    records=content["assets"]
    scope={"root_id":root_id} if root_id else {}
    by_path={canonical(catalog.path_for(r)):r for r in catalog.assets(scope)+catalog.assets({**scope,"view":"removed"})}
    plan=[]
    for record in records:
        if not isinstance(record,dict) or not isinstance(record.get("path"),str):
            raise ValueError("元数据条目无效。")
        row=by_path.get(canonical(record["path"]))
        if not row:
            continue
        tags=record.get("tags",[])
        if not isinstance(tags,list) or any(not isinstance(t,str) for t in tags):
            raise ValueError("标签格式无效。")
        rating=record.get("rating",0)
        if not isinstance(rating,int) or not 0<=rating<=5:
            raise ValueError("评分必须是 0–5。")
        plan.append({"id":row["id"],"tags":tags,"rating":rating,"favorite":int(bool(record.get("favorite",0))),"note":str(record.get("note","")),"source":str(record.get("source","")),"hidden":int(bool(record.get("hidden",0)))})
    catalog.restore_metadata(plan)
    return len(plan),len(records)-len(plan)


class ActionCommand(QUndoCommand):
    def __init__(self,text,undo,redo):
        super().__init__(text);self.undo_callback=undo;self.redo_callback=redo;self.first=True
    def undo(self):self.undo_callback()
    def redo(self):
        if self.first:self.first=False
        else:self.redo_callback()


def move_many(catalog,changes,unique_names=True):
    roots=catalog.roots(include_archived=True)
    plan=[];reserved=set();renamed=0
    for asset_id,destination in changes:
        row=catalog.asset(asset_id);src=catalog.path_for(row);dst=Path(destination).resolve()
        if not src or not src.is_file():raise ValueError('原文件暂时无法访问：'+row['name'])
        root=next((r for r in roots if r['id']==row['root_id']),None)
        if not root or not dst.parent.is_dir() or not dst.is_relative_to(Path(root['path']).resolve()):raise ValueError('请选择当前素材库内的文件夹。')
        if canonical(src)==canonical(dst):continue
        if src.stat().st_dev!=dst.parent.stat().st_dev:raise ValueError('此位置位于其他磁盘，请使用导出副本。')
        initial=dst;n=2
        while dst.exists() or canonical(dst) in reserved or catalog.db.execute('SELECT 1 FROM assets WHERE root_id=? AND rel_path=? AND id<>?',(root['id'],dst.relative_to(Path(root['path'])).as_posix(),asset_id)).fetchone():
            if not unique_names:raise ValueError('这个位置已有同名素材，未覆盖：'+dst.name)
            dst=initial.with_name(initial.stem[:210]+f' ({n})'+initial.suffix);n+=1
        if dst!=initial:renamed+=1
        reserved.add(canonical(dst));plan.append((row,src,dst,root))
    moved=[]
    try:
        # Filesystem work precedes the short SQL transaction so browsing metadata never waits on disk I/O.
        for row,src,dst,root in plan:src.rename(dst);moved.append((src,dst))
        with catalog.db:
            for row,src,dst,root in plan:
                catalog.db.execute('UPDATE assets SET rel_path=?,name=? WHERE id=?',(dst.relative_to(Path(root['path'])).as_posix(),dst.name,row['id']))
    except Exception:
        for src,dst in reversed(moved):dst.rename(src)
        raise
    return {'count':len(plan),'renamed':renamed,'undo':[(row['id'],str(src)) for row,src,dst,root in plan],'redo':[(row['id'],str(dst)) for row,src,dst,root in plan]}


def rename_directory(catalog,root_id,old_relative,new_name):
    validate_filename(new_name)
    root=next(r for r in catalog.roots(include_archived=True) if r['id']==root_id)
    base=Path(root['path']);old=base/old_relative;new=old.with_name(new_name)
    if not old.is_dir():raise ValueError('文件夹暂时无法访问。')
    if new.exists() and canonical(new)!=canonical(old):raise ValueError('已有同名文件夹，请换一个名称。')
    if old.name==new_name:return {'count':0}
    new_relative=new.relative_to(base).as_posix()
    rows=catalog.db.execute('SELECT id,rel_path FROM assets WHERE root_id=?',(root_id,)).fetchall()
    folders=catalog.folder_paths(root_id)
    old.rename(new)
    try:
        with catalog.db:
            for row in rows:
                if row['rel_path'].startswith(old_relative+'/'):
                    catalog.db.execute('UPDATE assets SET rel_path=? WHERE id=?',(new_relative+row['rel_path'][len(old_relative):],row['id']))
            from .folder_ops import remap_colors
            remap_colors(catalog,root_id,old_relative,new_relative)
            catalog.db.execute('DELETE FROM folders WHERE root_id=?',(root_id,))
            for folder in folders:
                changed=new_relative+folder[len(old_relative):] if folder==old_relative or folder.startswith(old_relative+'/') else folder
                catalog.db.execute('INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)',(root_id,changed))
    except Exception:
        new.rename(old);raise
    return {'count':1,'root_id':root_id,'old':old_relative,'new':new_relative}


class TaskCancelled(Exception):pass


def import_files(catalog,source_paths,target,root_id):
    """An explicit drop adds ordinary files to the current library; it never opens another library."""
    import shutil
    from .config import IGNORE_DIRS,IGNORE_FILES,kind_for
    library=next(r for r in catalog.roots(include_archived=True) if r['id']==root_id)
    base=Path(library['path']).resolve();target=Path(target).resolve()
    if not target.is_dir() or not target.is_relative_to(base):raise ValueError('当前文件夹暂时无法写入，请检查素材库位置。')
    created_files=[];created_dirs=[];existing=[];reserved=set();plan=[]
    cancel=getattr(catalog,'cancel_requested',lambda:False)
    report=getattr(catalog,'report_progress',lambda message:None)
    def unique(path):
        first=path;n=2
        while path.exists() or canonical(path) in reserved:
            path=first.with_name(first.stem[:210]+f' ({n})'+first.suffix);n+=1
        reserved.add(canonical(path));return path
    for raw in dict.fromkeys(source_paths):
        src=Path(raw).resolve()
        if not src.exists():continue
        if src.is_file() and not kind_for(src.suffix):continue
        if src.is_dir() and (base==src or base.is_relative_to(src)):
            # Never recursively import the current library into itself through an ancestor.
            if canonical(src)==canonical(target):continue
            raise ValueError('这个文件夹包含当前素材库，不能再拖入库中。可以拖入其中的具体素材。')
        destination=target/src.name
        if canonical(src)==canonical(destination):existing.append(str(src));continue
        destination=unique(destination)
        if src.is_dir():
            plan.append((None,destination))
            for directory,dirs,files in os.walk(src,followlinks=False):
                dirs[:]=[d for d in dirs if d not in IGNORE_DIRS and not d.startswith('.') and not Path(directory,d).is_symlink()]
                relative=Path(directory).relative_to(src)
                for d in dirs:plan.append((None,destination/relative/d))
                for name in files:
                    p=Path(directory,name)
                    if kind_for(p.suffix) and not p.is_symlink() and name not in IGNORE_FILES and not name.startswith(('.','~$')):plan.append((p,destination/relative/name))
        elif src.is_file() and not Path(raw).is_symlink():plan.append((src,destination))
    try:
        count=0;total=sum(1 for a,b in plan if a is not None);last_progress=0
        for src,dst in plan:
            if cancel():raise TaskCancelled()
            if not dst.resolve().is_relative_to(base):raise ValueError('目标位置已改变，已停止添加。')
            if src is None:
                if not dst.exists():dst.mkdir();created_dirs.append(str(dst))
                continue
            count+=1
            import time
            if time.monotonic()-last_progress>.06 or count==total:
                report(f'正在添加 {count} / {total} · {src.name}');last_progress=time.monotonic()
            temp=dst.with_name('.foldera-import-'+uuid.uuid4().hex+'.tmp')
            try:
                with src.open('rb') as source,temp.open('xb') as output:
                    while block:=source.read(1024*1024):
                        if cancel():raise TaskCancelled()
                        output.write(block)
                shutil.copystat(src,temp)
                if dst.exists():raise FileExistsError('目标位置出现同名文件，原文件未覆盖：'+dst.name)
                temp.rename(dst)
                stat=dst.stat();created_files.append({'path':str(dst),'size':stat.st_size,'mtime_ns':stat.st_mtime_ns})
            finally:
                if temp.exists():temp.unlink()
    except Exception:
        for row in reversed(created_files):
            p=Path(row['path'])
            if p.exists() and p.stat().st_size==row['size'] and p.stat().st_mtime_ns==row['mtime_ns']:p.unlink()
        for directory in reversed(created_dirs):
            try:Path(directory).rmdir()
            except OSError:pass
        raise
    return {'count':len(created_files),'files':created_files,'directories':created_dirs,'existing':existing,'root_id':root_id,'target':str(target),'sources':list(source_paths)}


def undo_import(catalog,result):
    library=next(r for r in catalog.roots(include_archived=True) if r['id']==result['root_id'])
    base=Path(library['path']).resolve();removed=[];preserved=0
    for row in result['files']:
        p=Path(row['path'])
        if not p.resolve().is_relative_to(base):preserved+=1;continue
        if not p.exists():continue
        stat=p.stat()
        if stat.st_size==row['size'] and stat.st_mtime_ns==row['mtime_ns']:
            p.unlink();removed.append(p.relative_to(base).as_posix())
        else:preserved+=1
    with catalog.db:
        for relative in removed:catalog.db.execute('DELETE FROM assets WHERE root_id=? AND rel_path=?',(result['root_id'],relative))
    for directory in reversed(result['directories']):
        try:Path(directory).rmdir()
        except OSError:pass
    return {'removed':len(removed),'preserved':preserved}
