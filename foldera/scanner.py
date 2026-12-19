"""Cancellable background indexing and content hashing."""
from collections import deque
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
import time
from pathlib import Path
from PIL import Image, ImageOps, UnidentifiedImageError
from PySide6.QtCore import QThread, Signal
from .config import IGNORE_DIRS, IGNORE_FILES, kind_for, canonical
from .store import Catalog


def image_metadata(path, destination, kind):
    width = height = 0
    palette = []
    thumb = ""
    try:
        if kind in {"image", "design"}:
            with Image.open(path) as original:
                width,height = original.size
                if width*height > 180_000_000:
                    return width,height,palette,thumb
                original.thumbnail((720,720))
                im = ImageOps.exif_transpose(original).convert("RGBA")
                width,height = ((height,width) if original.getexif().get(274) in {5,6,7,8} else (width,height))
                im.save(destination,"WEBP",quality=84,method=0)
                thumb = destination.name
                sample=Image.new("RGB",im.size,"#32343a")
                sample.paste(im,mask=im.getchannel("A"))
                sample.thumbnail((80,80))
                quantized=sample.quantize(colors=5,method=Image.Quantize.MEDIANCUT)
                colors=quantized.getpalette()
                palette=["#%02x%02x%02x"%tuple(colors[i*3:i*3+3]) for _,i in sorted(quantized.getcolors(),reverse=True)]
        elif kind == "vector":
            from PySide6.QtGui import QImageReader
            from PySide6.QtCore import QSize
            reader=QImageReader(str(path))
            size=reader.size()
            width,height=max(0,size.width()),max(0,size.height())
            if size.isValid():
                reader.setScaledSize(size.scaled(QSize(720,720), __import__('PySide6.QtCore',fromlist=['Qt']).Qt.AspectRatioMode.KeepAspectRatio))
            im=reader.read()
            if not im.isNull() and im.save(str(destination),"WEBP"):
                thumb=destination.name
    except (OSError, ValueError, UnidentifiedImageError, Image.DecompressionBombError, RuntimeError):
        pass
    return width,height,palette,thumb


def image_dimensions(path,destination,kind):
    """Read layout dimensions without decoding pixels or generating a thumbnail."""
    width=height=0
    try:
        if kind in {'image','design'}:
            with Image.open(path) as original:
                width,height=original.size
                if original.getexif().get(274) in {5,6,7,8}:width,height=height,width
        elif kind=='vector':
            from PySide6.QtGui import QImageReader
            size=QImageReader(str(path)).size()
            width,height=max(0,size.width()),max(0,size.height())
    except (OSError,ValueError,UnidentifiedImageError,Image.DecompressionBombError,RuntimeError):
        pass
    return width,height,[],''


class Indexer(QThread):
    progress=Signal(str,int)
    changed=Signal()
    completed=Signal(dict)

    def __init__(self,data_dir,roots=None,hash_only=False,parent=None,lazy_thumbnails=False):
        super().__init__(parent)
        self.data_dir=Path(data_dir)
        self.root_ids=roots
        self.hash_only=hash_only
        self.lazy_thumbnails=lazy_thumbnails
        self.cancelled=False

    def cancel(self):
        self.cancelled=True
        cancel=getattr(self,"_native_cancel",None)
        if cancel:cancel()

    def run(self):
        from .native import library,run_scan
        if library() is not None:
            # Complete exactly once even when opening a locked/offline catalog fails.
            catalog=None
            result={"files":0,"updated":0,"errors":[],"directories":[],"cancelled":False,"hash":self.hash_only}
            try:
                catalog=Catalog(self.data_dir)
                catalog.close();catalog=None
                result=run_scan(self)
            except Exception as exc:
                result["errors"].append(str(exc))
            finally:
                if catalog:catalog.close()
                result["cancelled"]=self.cancelled
                self.completed.emit(result)
            return
        catalog=None
        result={"files":0,"updated":0,"errors":[],"directories":[],"cancelled":False,"hash":self.hash_only}
        try:
            catalog=Catalog(self.data_dir)
            if self.hash_only:
                rows=catalog.assets({"root_id":self.root_ids[0]}) if self.root_ids else catalog.assets()
                for i,row in enumerate(rows):
                    if self.cancelled:
                        break
                    self.progress.emit("查找重复 · "+row["name"],i+1)
                    if row["missing"] or row["fingerprint"]:
                        continue
                    try:
                        p=catalog.path_for(row)
                        before=p.stat()
                        h=hashlib.sha256()
                        with p.open("rb") as stream:
                            while block:=stream.read(1024*1024):
                                if self.cancelled:
                                    break
                                h.update(block)
                        after=p.stat()
                        if not self.cancelled and before.st_mtime_ns==after.st_mtime_ns and before.st_size==after.st_size:
                            catalog.update([row["id"]],fingerprint=h.hexdigest())
                            result["updated"]+=1
                    except OSError as exc:
                        result["errors"].append(str(exc))
                    result["files"]+=1
                self.changed.emit()
            else:
                for root in catalog.roots():
                    if self.cancelled:
                        break
                    if self.root_ids and root["id"] not in self.root_ids:
                        continue
                    self._scan_root(catalog,root,result)
        except Exception as exc:
            result["errors"].append(str(exc))
        finally:
            if catalog:
                catalog.close()
            result["cancelled"]=self.cancelled
            self.completed.emit(result)

    def _scan_root(self,catalog,root,result):
        db=catalog.db
        base=Path(root["path"])
        if not base.is_dir():
            with db:
                db.execute("UPDATE assets SET missing=1 WHERE root_id=?",(root["id"],))
            result["errors"].append("映射离线："+str(base))
            return
        previous={r["rel_path"]:dict(r) for r in db.execute("SELECT * FROM assets WHERE root_id=?",(root["id"],))}
        identities={r["identity"]:r for r in previous.values() if r["identity"]}
        seen=set()
        seen_dirs=[]
        walk_errors=[]
        def onerror(error):
            walk_errors.append(str(error))
        pending=deque()
        last_publish=time.monotonic()

        def publish_next():
            nonlocal last_publish
            p,rel,stat,identity,kind,ext,future=pending.popleft()
            try:
                width,height,palette,thumb=future.result()
                rgb=tuple(int(palette[0][i:i+2],16) for i in (1,3,5)) if palette else (-1,-1,-1)
                values=(root["id"],rel,p.name,ext,kind,stat.st_size,stat.st_mtime_ns,time.time(),width,height,json.dumps(palette),*rgb,thumb,identity)
                db.execute("""INSERT INTO assets(root_id,rel_path,name,ext,kind,size,mtime_ns,added,width,height,palette,red,green,blue,thumb,identity)
                    VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)
                    ON CONFLICT(root_id,rel_path) DO UPDATE SET name=excluded.name,ext=excluded.ext,kind=excluded.kind,size=excluded.size,
                    mtime_ns=excluded.mtime_ns,width=excluded.width,height=excluded.height,palette=excluded.palette,red=excluded.red,green=excluded.green,blue=excluded.blue,
                    thumb=excluded.thumb,identity=excluded.identity,missing=0,fingerprint=''""",values)
                result["updated"]+=1

                now=time.monotonic()
                if result['updated']==1 or now-last_publish>=.25:
                    db.commit()
                    self.changed.emit()
                    last_publish=now
            except (OSError,ValueError) as exc:
                result['errors'].append(str(p)+': '+str(exc))

        with ThreadPoolExecutor(max_workers=2,thread_name_prefix="thumbnail") as pool:
            for directory,dirs,files in os.walk(base,followlinks=False,onerror=onerror):
                if self.cancelled:
                    break
                dirs[:]=[d for d in dirs if d not in IGNORE_DIRS and not d.startswith('.') and not Path(directory,d).is_symlink() and canonical(Path(directory,d))!=canonical(self.data_dir)]
                result["directories"].append(directory)
                seen_dirs.append(Path(directory).relative_to(base).as_posix())
                for filename in files:
                    if self.cancelled:
                        break
                    if filename in IGNORE_FILES or filename.startswith((".","~$")) or filename.lower().endswith((".tmp",".part",".crdownload")):
                        continue
                    p=Path(directory,filename)
                    if p.is_symlink():
                        continue
                    if not kind_for(p.suffix):
                        continue
                    rel=p.relative_to(base).as_posix()
                    seen.add(rel)
                    result["files"]+=1
                    if result["files"]%8==0:
                        self.progress.emit("索引 · "+filename,result["files"])
                    try:
                        stat=p.stat()
                        identity=f"{stat.st_dev}:{stat.st_ino}" if stat.st_ino else ""
                        old=previous.get(rel)
                        if old is None and identity in identities:
                            candidate=identities[identity]
                            if not (base / candidate["rel_path"]).exists() or canonical(base / candidate["rel_path"])==canonical(p):
                                old=candidate
                                seen.add(old["rel_path"])
                                db.execute("UPDATE assets SET rel_path=?,name=?,ext=?,kind=?,missing=0 WHERE id=?",(rel,filename,p.suffix.lower().lstrip("."),kind_for(p.suffix),old["id"]))
                        if old and old["mtime_ns"]==stat.st_mtime_ns and old["size"]==stat.st_size and (not old["thumb"] or (self.data_dir/"thumbs"/old["thumb"]).exists()):
                            if old["missing"]:
                                db.execute("UPDATE assets SET missing=0 WHERE id=?",(old["id"],))
                            continue
                        ext=p.suffix.lower().lstrip('.')
                        kind=kind_for(ext)
                        cache_key=hashlib.sha256(f"{root['id']}/{rel}/{stat.st_mtime_ns}/{stat.st_size}".encode()).hexdigest()+".webp"
                        future=pool.submit(image_dimensions if self.lazy_thumbnails else image_metadata,p,self.data_dir/"thumbs"/cache_key,kind)
                        pending.append((p,rel,stat,identity,kind,ext,future))
                        # Show the first result immediately; bound decoded work and memory after it.
                        if result['updated']==0 or len(pending)>=4:
                            publish_next()
                        while pending and pending[0][-1].done() and not self.cancelled:
                            publish_next()
                    except (OSError,ValueError) as exc:
                        result["errors"].append(str(p)+": "+str(exc))
                while pending and not self.cancelled:
                    publish_next()
                db.commit()
            for entry in pending:
                entry[-1].cancel()
        if not self.cancelled and not walk_errors:
            db.execute("DELETE FROM folders WHERE root_id=?",(root["id"],))
            db.executemany("INSERT INTO folders(root_id,rel_path) VALUES(?,?)",[(root["id"],d) for d in seen_dirs if d!="."])
            missing=[(r["id"],) for rel,r in previous.items() if rel not in seen]
            db.executemany("UPDATE assets SET missing=1 WHERE id=?",missing)
            db.execute("UPDATE roots SET last_scan=? WHERE id=?",(time.time(),root["id"]))
        db.commit()
        result["errors"].extend(walk_errors)
        self.changed.emit()
