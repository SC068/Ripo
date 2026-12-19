"""SQLite metadata catalog; stores references, never originals."""
import json
import os
import sqlite3
import time
from pathlib import Path
from .config import canonical

SCHEMA = """
CREATE TABLE IF NOT EXISTS roots(id INTEGER PRIMARY KEY, path TEXT NOT NULL UNIQUE, name TEXT NOT NULL, last_scan REAL DEFAULT 0);
CREATE TABLE IF NOT EXISTS assets(
 id INTEGER PRIMARY KEY, root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,
 rel_path TEXT NOT NULL, name TEXT NOT NULL, ext TEXT NOT NULL, kind TEXT NOT NULL,
 size INTEGER DEFAULT 0, mtime_ns INTEGER DEFAULT 0, added REAL NOT NULL,
 width INTEGER DEFAULT 0, height INTEGER DEFAULT 0, palette TEXT DEFAULT '[]',
 red INTEGER DEFAULT -1, green INTEGER DEFAULT -1, blue INTEGER DEFAULT -1,
 thumb TEXT DEFAULT '', fingerprint TEXT DEFAULT '', identity TEXT DEFAULT '',
 rating INTEGER DEFAULT 0 CHECK(rating BETWEEN 0 AND 5), favorite INTEGER DEFAULT 0,
 note TEXT DEFAULT '', source TEXT DEFAULT '', hidden INTEGER DEFAULT 0, missing INTEGER DEFAULT 0,
 UNIQUE(root_id, rel_path));
CREATE TABLE IF NOT EXISTS tags(id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE COLLATE NOCASE);
CREATE TABLE IF NOT EXISTS asset_tags(asset_id INTEGER REFERENCES assets(id) ON DELETE CASCADE, tag_id INTEGER REFERENCES tags(id) ON DELETE CASCADE, PRIMARY KEY(asset_id, tag_id));
CREATE TABLE IF NOT EXISTS folder_settings(root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE, rel_path TEXT NOT NULL, color TEXT DEFAULT '', PRIMARY KEY(root_id,rel_path));
CREATE TABLE IF NOT EXISTS folder_order(root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE, rel_path TEXT NOT NULL, position INTEGER NOT NULL, PRIMARY KEY(root_id,rel_path));
CREATE TABLE IF NOT EXISTS folders(root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE, rel_path TEXT NOT NULL, PRIMARY KEY(root_id,rel_path));
CREATE TABLE IF NOT EXISTS collections(id INTEGER PRIMARY KEY, name TEXT NOT NULL, filters TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS idx_assets_scope ON assets(root_id, hidden, missing);
CREATE INDEX IF NOT EXISTS idx_assets_sort ON assets(mtime_ns);
CREATE INDEX IF NOT EXISTS idx_assets_identity ON assets(root_id,identity);
CREATE INDEX IF NOT EXISTS idx_assets_hash ON assets(fingerprint);
PRAGMA user_version=1;
"""

class Catalog:
    def __init__(self, data_dir):
        self.data_dir = Path(data_dir)
        from .native import database
        self.db = database(self.data_dir / "catalog.sqlite3", timeout=30)
        if self.db is None:
            self.db = sqlite3.connect(str(self.data_dir / "catalog.sqlite3"), timeout=30)
        self.db.row_factory = sqlite3.Row
        self.db.execute("PRAGMA foreign_keys=ON")
        self.db.execute("PRAGMA journal_mode=WAL")
        self.db.execute("PRAGMA busy_timeout=30000")
        self.db.executescript(SCHEMA)
        columns={r[1] for r in self.db.execute("PRAGMA table_info(roots)")}
        if "archived" not in columns:self.db.execute("ALTER TABLE roots ADD COLUMN archived INTEGER DEFAULT 0")
        columns={r[1] for r in self.db.execute("PRAGMA table_info(collections)")}
        if "library_id" not in columns:
            self.db.execute("ALTER TABLE collections ADD COLUMN library_id INTEGER REFERENCES roots(id)")
            for row in self.db.execute("SELECT id,filters FROM collections").fetchall():
                filters=json.loads(row["filters"])
                root=filters.get("root_id") or next(iter(self.roots()),{}).get("id")
                if root:self.db.execute("UPDATE collections SET library_id=? WHERE id=?",(root,row["id"]))
        self.db.commit()

        from .native import bind_catalog
        bind_catalog(self)

    def close(self):
        self.db.close()

    def roots(self,include_archived=False):
        return [dict(r) for r in self.db.execute("SELECT * FROM roots"+("" if include_archived else " WHERE archived=0")+" ORDER BY name COLLATE NOCASE")]

    def open_library(self,path):
        actual=str(Path(path).resolve())
        if not Path(actual).is_dir():raise ValueError("这个文件夹暂时无法访问。")
        for root in self.roots(include_archived=True):
            if canonical(root["path"])==canonical(actual):
                with self.db:self.db.execute("UPDATE roots SET archived=0 WHERE id=?",(root["id"],))
                return root["id"],False
        with self.db:
            cur=self.db.execute("INSERT INTO roots(path,name) VALUES(?,?)",(actual,Path(actual).name or actual))
        return cur.lastrowid,True

    def archive_library(self,root_id,archived=True):
        with self.db:self.db.execute("UPDATE roots SET archived=? WHERE id=?",(int(archived),root_id))

    def rename_library(self,root_id,name):
        with self.db:self.db.execute("UPDATE roots SET name=? WHERE id=?",(name,root_id))

    def add_root(self, path):
        actual = str(Path(path).resolve())
        if not Path(actual).is_dir():
            raise ValueError("请选择一个可访问的文件夹。")
        key = canonical(actual)
        for r in self.roots():
            other = canonical(r["path"])
            try:
                overlap = os.path.commonpath([key, other]) in (key, other)
            except ValueError:
                overlap = False
            if overlap:
                raise ValueError("此目录已被映射，或与已有映射重叠：\n" + r["path"])
        with self.db:
            cur = self.db.execute("INSERT INTO roots(path,name) VALUES(?,?)", (actual, Path(actual).name or actual))
        return cur.lastrowid

    def relink_root(self, root_id, path):
        actual = str(Path(path).resolve())
        if not Path(actual).is_dir():
            raise ValueError("新路径不可访问。")
        key = canonical(actual)
        for r in self.roots():
            if r["id"] == root_id:
                continue
            try:
                if os.path.commonpath([key, canonical(r["path"])]) in (key, canonical(r["path"])):
                    raise ValueError("新位置与已有映射重叠。")
            except ValueError as exc:
                if "重叠" in str(exc):
                    raise
        with self.db:
            self.db.execute("UPDATE roots SET path=?,name=? WHERE id=?", (actual, Path(actual).name or actual, root_id))
            self.db.execute("UPDATE assets SET missing=0 WHERE root_id=?", (root_id,))

    def remove_root(self, root_id):
        with self.db:
            self.db.execute("DELETE FROM roots WHERE id=?", (root_id,))

    def path_for(self, row):
        if not row:
            return None
        root = row.get("root_path") if isinstance(row, dict) else None
        if root is None:
            found = self.db.execute("SELECT path FROM roots WHERE id=?", (row["root_id"],)).fetchone()
            if not found:
                return None
            root = found[0]
        return Path(root) / Path(row["rel_path"])

    @staticmethod
    def _like(value):
        return value.replace("\\", "\\\\").replace("%", "\\%").replace("_", "\\_")

    def assets(self, filters=None):
        f = filters or {}
        conditions, args = ["a.hidden=?"], [int(f.get("view") == "removed")]
        view = f.get("view", "all")
        if view == "favorites":
            conditions.append("a.favorite=1")
        elif view == "untagged":
            conditions.append("NOT EXISTS(SELECT 1 FROM asset_tags WHERE asset_id=a.id)")
        elif view == "missing":
            conditions.append("a.missing=1")
        elif view == "recent":
            conditions.append("a.added>=?")
            args.append(time.time()-7*86400)
        elif view == "duplicates":
            conditions.append("a.fingerprint<>'' AND a.fingerprint IN (SELECT fingerprint FROM assets WHERE hidden=0 AND missing=0 AND fingerprint<>'' AND root_id=a.root_id GROUP BY fingerprint HAVING COUNT(*)>1)")
        if 'ids' in f:
            ids=[int(value) for value in f['ids'] if str(value).isdigit()]
            conditions.append('a.id IN ('+','.join('?' for _ in ids)+')' if ids else '0')
            args.extend(ids)
        if f.get("root_id"):
            conditions.append("a.root_id=?")
            args.append(f["root_id"])
        if f.get("folder"):
            prefix = f["folder"].replace("\\", "/").strip("/") + "/"
            conditions.append("a.rel_path LIKE ? ESCAPE '\\'")
            args.append(self._like(prefix)+"%")
        if f.get('direct_children'):
            prefix=f.get('folder','').replace('\\','/').strip('/')
            if prefix:
                conditions.append("instr(substr(a.rel_path, ?), '/')=0");args.append(len(prefix)+2)
            else:conditions.append("instr(a.rel_path, '/')=0")
        if f.get("kind"):
            conditions.append("a.kind=?")
            args.append(f["kind"])
        if f.get("rating"):
            conditions.append("a.rating>=?")
            args.append(int(f["rating"]))
        if f.get("extension"):
            conditions.append("a.ext=?")
            args.append(f["extension"].lower().lstrip("."))
        for tag in f.get("tags", []):
            conditions.append("EXISTS(SELECT 1 FROM asset_tags at JOIN tags t ON t.id=at.tag_id WHERE at.asset_id=a.id AND t.name=? COLLATE NOCASE)")
            args.append(tag)
        for word in f.get("query", "").strip().split():
            conditions.append("(a.name LIKE ? ESCAPE '\\' OR a.rel_path LIKE ? ESCAPE '\\' OR a.note LIKE ? ESCAPE '\\' OR a.source LIKE ? ESCAPE '\\' OR EXISTS(SELECT 1 FROM asset_tags at JOIN tags t ON t.id=at.tag_id WHERE at.asset_id=a.id AND t.name LIKE ? ESCAPE '\\'))")
            args.extend(["%"+self._like(word)+"%"]*5)
        color = f.get("color", "")
        if color:
            rgb = [int(color[i:i+2],16) for i in (1,3,5)]
            conditions.append("a.red>=0 AND ((a.red-?)*(a.red-?)+(a.green-?)*(a.green-?)+(a.blue-?)*(a.blue-?))<22000")
            args.extend([v for v in rgb for _ in range(2)])
        if f.get("min_width"):
            conditions.append("a.width>=?")
            args.append(int(f["min_width"]))
        if f.get('min_size'):
            conditions.append('a.size>=?');args.append(int(f['min_size']))
        if f.get('added_after'):
            conditions.append('a.added>=?');args.append(float(f['added_after']))
        sorts = {"added": "a.added", "name": "a.name COLLATE NOCASE", "modified": "a.mtime_ns", "size": "a.size", "rating": "a.rating", "type": "a.ext", "dimensions": "a.width*a.height", "random": "a.id*1103515245%2147483647"}
        order = sorts.get(f.get("sort"), "a.added")
        direction = "ASC" if f.get("ascending") else "DESC"
        if view=="duplicates":order="a.fingerprint, "+order
        sql = """SELECT a.*,r.path AS root_path,r.name AS root_name,
        (SELECT group_concat(name, char(31)) FROM (SELECT t.name FROM tags t JOIN asset_tags at ON at.tag_id=t.id WHERE at.asset_id=a.id ORDER BY t.name COLLATE NOCASE)) AS tag_names
        FROM assets a JOIN roots r ON a.root_id=r.id WHERE """ + " AND ".join(conditions) + f" ORDER BY {order} {direction},a.id DESC"
        return [self._decode(r) for r in self.db.execute(sql,args)]

    def asset(self, asset_id):
        row = self.db.execute("""SELECT a.*,r.path AS root_path,r.name AS root_name,
          (SELECT group_concat(name,char(31)) FROM (SELECT t.name FROM tags t JOIN asset_tags at ON at.tag_id=t.id WHERE at.asset_id=a.id ORDER BY t.name COLLATE NOCASE)) AS tag_names
          FROM assets a JOIN roots r ON r.id=a.root_id WHERE a.id=?""", (asset_id,)).fetchone()
        return self._decode(row) if row else None

    @staticmethod
    def _decode(row):
        result = dict(row)
        result["tags"] = (result.pop("tag_names", None) or "").split(chr(31))
        result["tags"] = [x for x in result["tags"] if x]
        try:
            result["palette"] = json.loads(result["palette"] or "[]")
        except (ValueError, TypeError):
            result["palette"] = []
        return result

    def update(self, ids, **changes):
        allowed = {"name", "rel_path", "mtime_ns", "fingerprint", "rating", "favorite", "note", "source", "hidden", "missing"}
        changes = {k:v for k,v in changes.items() if k in allowed}
        if not ids or not changes:
            return
        with self.db:
            self.db.executemany("UPDATE assets SET " + ",".join(k+"=?" for k in changes) + " WHERE id=?", [list(changes.values())+[i] for i in ids])

    def metadata_snapshot(self, ids):
        return [{k:r[k] for k in ("id","rating","favorite","note","source","hidden","tags")} for i in ids if (r:=self.asset(i))]

    def restore_metadata(self, snapshot):
        with self.db:
            for row in snapshot:
                self.db.execute("UPDATE assets SET rating=?,favorite=?,note=?,source=?,hidden=? WHERE id=?", [row[k] for k in ("rating","favorite","note","source","hidden","id")])
                self._set_tags(row["id"],row["tags"])

    def _set_tags(self, asset_id, names):
        self.db.execute("DELETE FROM asset_tags WHERE asset_id=?", (asset_id,))
        for name in dict.fromkeys(n.strip()[:80] for n in names if n.strip()):
            self.db.execute("INSERT OR IGNORE INTO tags(name) VALUES(?)", (name,))
            tag_id = self.db.execute("SELECT id FROM tags WHERE name=? COLLATE NOCASE",(name,)).fetchone()[0]
            self.db.execute("INSERT OR IGNORE INTO asset_tags(asset_id,tag_id) VALUES(?,?)",(asset_id,tag_id))

    def set_tags(self, ids, names, mode="replace"):
        with self.db:
            for asset_id in ids:
                existing = self.asset(asset_id)["tags"]
                values = names if mode == "replace" else existing + names if mode == "add" else [n for n in existing if n.casefold() not in {s.casefold() for s in names}]
                self._set_tags(asset_id,values)

    def tags(self,root_id=None):
        where=" WHERE a.root_id=?" if root_id is not None else ""
        return [dict(r) for r in self.db.execute("""SELECT t.id,t.name,COUNT(CASE WHEN a.hidden=0 THEN 1 END) AS count FROM tags t
         LEFT JOIN asset_tags at ON t.id=at.tag_id LEFT JOIN assets a ON a.id=at.asset_id"""+where+" GROUP BY t.id ORDER BY t.name COLLATE NOCASE",(root_id,) if root_id is not None else ())]

    def rename_tag(self, tag_id, name,root_id=None):
        name=name.strip()
        if not name:return
        old=self.db.execute("SELECT name FROM tags WHERE id=?",(tag_id,)).fetchone()
        if not old:return
        if root_id is None:
            with self.db:self.db.execute("UPDATE tags SET name=? WHERE id=?",(name,tag_id))
            return
        rows=self.db.execute("SELECT a.id FROM assets a JOIN asset_tags at ON at.asset_id=a.id WHERE a.root_id=? AND at.tag_id=?",(root_id,tag_id)).fetchall()
        with self.db:
            for row in rows:
                tags=self.asset(row[0])["tags"]
                self._set_tags(row[0],[name if t.casefold()==old[0].casefold() else t for t in tags])

    def delete_tag(self, tag_id,root_id=None):
        with self.db:
            if root_id is None:self.db.execute("DELETE FROM tags WHERE id=?",(tag_id,))
            else:self.db.execute("DELETE FROM asset_tags WHERE tag_id=? AND asset_id IN (SELECT id FROM assets WHERE root_id=?)",(tag_id,root_id))

    def folder_paths(self, root_id):
        result = {r[0] for r in self.db.execute("SELECT rel_path FROM folders WHERE root_id=?",(root_id,)) if r[0]}
        for row in self.db.execute("SELECT rel_path FROM assets WHERE root_id=?",(root_id,)):
            parent = Path(row[0]).parent
            while str(parent) != ".":
                result.add(parent.as_posix())
                parent = parent.parent
        positions=self.folder_order(root_id)
        return sorted(result,key=lambda rel:(len(Path(rel).parts),Path(rel).parent.as_posix(),positions.get(rel,10**9),rel.casefold()))

    def folder_order(self,root_id):
        return dict(self.db.execute('SELECT rel_path,position FROM folder_order WHERE root_id=?',(root_id,)))

    def set_folder_order(self,root_id,positions):
        with self.db:
            self.db.execute('DELETE FROM folder_order WHERE root_id=?',(root_id,))
            self.db.executemany('INSERT INTO folder_order(root_id,rel_path,position) VALUES(?,?,?)',[(root_id,rel,pos) for rel,pos in positions.items()])

    def place_folders(self,root_id,paths,anchor,after=False):
        parent=Path(anchor).parent
        siblings=[rel for rel in self.folder_paths(root_id) if Path(rel).parent==parent]
        paths=[rel for rel in siblings if rel in paths]
        if not paths or anchor in paths:return
        remaining=[rel for rel in siblings if rel not in paths]
        index=remaining.index(anchor)+int(after)
        remaining[index:index]=paths
        positions=self.folder_order(root_id)
        positions.update({rel:i for i,rel in enumerate(remaining)})
        self.set_folder_order(root_id,positions)

    def counts(self,root_id=None):
        where=" WHERE root_id=?" if root_id is not None else ""
        args=[time.time()-7*86400]+([root_id] if root_id is not None else [])
        row = self.db.execute("""SELECT COUNT(CASE WHEN hidden=0 THEN 1 END) total,
        COUNT(CASE WHEN hidden=0 AND favorite=1 THEN 1 END) favorites,
        COUNT(CASE WHEN hidden=1 THEN 1 END) removed,
        COUNT(CASE WHEN hidden=0 AND missing=1 THEN 1 END) missing,
        COUNT(CASE WHEN hidden=0 AND added>=? THEN 1 END) recent,
        COALESCE(SUM(CASE WHEN hidden=0 THEN size ELSE 0 END),0) bytes FROM assets"""+where,args).fetchone()
        result = dict(row)
        result["untagged"] = self.db.execute("SELECT COUNT(*) FROM assets a WHERE hidden=0 AND NOT EXISTS(SELECT 1 FROM asset_tags WHERE asset_id=a.id)"+(" AND root_id=?" if root_id is not None else ""),(root_id,) if root_id is not None else ()).fetchone()[0]
        result["all"] = result["total"]
        return result

    def collections(self,root_id=None):
        query="SELECT * FROM collections"+(" WHERE library_id=?" if root_id is not None else "")+" ORDER BY id"
        return [{"id":r["id"],"name":r["name"],"filters":json.loads(r["filters"])} for r in self.db.execute(query,(root_id,) if root_id is not None else ())]

    def save_collection(self,name,filters,root_id=None):
        root_id=root_id or filters.get("root_id")
        if root_id is None:
            roots=self.roots()
            root_id=roots[0]["id"] if len(roots)==1 else None
        with self.db:
            self.db.execute("INSERT INTO collections(name,filters,library_id) VALUES(?,?,?)",(name,json.dumps(filters,ensure_ascii=False),root_id))

    def delete_collection(self,collection_id):
        with self.db:
            self.db.execute("DELETE FROM collections WHERE id=?",(collection_id,))

    def backup(self, destination):
        if getattr(self.db, "native_backend", False):
            self.db.backup(destination)
            return
        target = sqlite3.connect(str(destination))
        try:
            self.db.backup(target)
        finally:
            target.close()

    def rename_asset(self, asset_id, new_name):
        row = self.asset(asset_id)
        old = self.path_for(row)
        if not old or not old.is_file():
            raise ValueError("原文件不存在，请重新扫描映射文件夹。")
        if not new_name.strip() or any(c in new_name for c in '<>:"/\\|?*') or new_name.rstrip(". ") != new_name:
            raise ValueError("名称为空或含有不允许的字符。")
        if new_name.split(".")[0].upper() in {"CON","PRN","AUX","NUL",*[f"COM{i}" for i in range(1,10)],*[f"LPT{i}" for i in range(1,10)]}:
            raise ValueError("不能使用 Windows 保留名称。")
        new = old.with_name(new_name)
        if new == old:
            return
        if new.exists() and canonical(new) != canonical(old):
            raise ValueError("目标文件已存在："+new.name)
        # On Windows Path.rename fails instead of overwriting an existing file.
        old.rename(new)
        try:
            relative = new.relative_to(Path(row["root_path"])).as_posix()
            self.update([asset_id],rel_path=relative,name=new.name,mtime_ns=new.stat().st_mtime_ns)
        except Exception:
            new.rename(old)
            raise

    def move_assets(self, ids, target_dir):
        """Explicit move within mapped roots; preserve all metadata."""
        target = Path(target_dir).resolve()
        dest_root = next((r for r in self.roots() if target.is_relative_to(Path(r["path"]).resolve())),None)
        if not dest_root or not target.is_dir():
            raise ValueError("目标必须是已映射目录内的文件夹。")
        pairs = []
        for asset_id in ids:
            row = self.asset(asset_id)
            src = self.path_for(row)
            dst = target / src.name
            if canonical(src) == canonical(dst):
                continue
            if not src.is_file():
                raise ValueError("文件不存在："+str(src))
            if dst.exists() or any(canonical(p[2])==canonical(dst) for p in pairs):
                raise ValueError("目标重名，未移动任何文件："+dst.name)
            if src.stat().st_dev != target.stat().st_dev:
                raise ValueError("为保证移动可回退，请在同一磁盘内移动；跨盘请使用导出副本。")
            pairs.append((row,src,dst))
        moved = []
        try:
            with self.db:
                for row,src,dst in pairs:
                    src.rename(dst)
                    moved.append((src,dst))
                    self.db.execute("UPDATE assets SET root_id=?,rel_path=?,name=? WHERE id=?",(dest_root["id"],dst.relative_to(Path(dest_root["path"])).as_posix(),dst.name,row["id"]))
        except Exception:
            for src,dst in reversed(moved):
                dst.rename(src)
            raise
        return len(moved)
