"""Verified, resumable conversion from mapped directories to an owned flat library.
Prepare only copies into a sibling staging directory. Apply requires the app lock to be absent.
The entire original tree and SQLite snapshot are retained as a recovery backup.
"""
from __future__ import annotations
import re
import argparse, concurrent.futures, hashlib, json, os, shutil, sqlite3, struct, time, uuid, math
from pathlib import Path

def atomic_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_suffix(path.suffix + ".tmp")
    temp.write_text(json.dumps(value, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    os.replace(temp, path)

def sha256_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        while block := source.read(4 * 1024 * 1024): digest.update(block)
    return digest.hexdigest()

def verified_copy(stage, row):
    uid, storage = row.get("uid", ""), row.get("storage_path", "")
    ext = row.get("ext", "")
    expected = "images/" + uid + ("." + ext if ext else "")
    if not re.fullmatch(r"[0-9a-f]{32}", uid) or storage != expected: return False
    filename = storage.removeprefix("images/")
    if re.search(r'[<>:"/\\|?*\x00-\x1f]', filename) or filename.endswith((".", " ")): return False
    path = stage / storage
    if path.is_symlink() or not path.resolve().is_relative_to((stage / "images").resolve()): return False
    if row.get("missing") and not row.get("verified_sha256"): return not path.exists()
    return path.is_file() and path.stat().st_size == row.get("size") and sha256_file(path) == row.get("verified_sha256")

def connect(data):
    db = sqlite3.connect(data / "catalog.sqlite3", timeout=30)
    db.row_factory = sqlite3.Row
    return db

def prepare(data, root_id):
    db = connect(data)
    library = dict(db.execute("SELECT * FROM roots WHERE id=?", (root_id,)).fetchone())
    base = Path(library["path"])
    stage = base.with_name(base.name + ".foldera-staging")
    stage.mkdir(exist_ok=True)
    (stage / "images").mkdir(exist_ok=True)
    (stage / "metadata").mkdir(exist_ok=True)
    snapshot = sqlite3.connect(stage / "migration-catalog.sqlite3")
    db.backup(snapshot); snapshot.close()
    records = [dict(r) for r in db.execute("SELECT * FROM assets WHERE root_id=?", (root_id,))]
    tags = {}
    for row in db.execute("SELECT at.asset_id,t.name FROM asset_tags at JOIN tags t ON t.id=at.tag_id JOIN assets a ON a.id=at.asset_id WHERE a.root_id=?", (root_id,)):
        tags.setdefault(row[0], []).append(row[1])
    namespace = uuid.uuid5(uuid.NAMESPACE_URL, str(base.resolve()).casefold())
    def transfer(row):
        uid = uuid.uuid5(namespace, str(row["id"])).hex
        source = base / row["rel_path"]
        filename = uid + ("." + row["ext"] if row["ext"] else "")
        destination = stage / "images" / filename
        receipt = stage / "metadata" / (uid + ".json")
        existing = json.loads(receipt.read_text(encoding="utf-8")) if receipt.exists() else {}
        if not source.is_file():
            if not row["missing"]: raise RuntimeError(f"Missing source: {source}")
            row["missing"] = 1; digest = ""
        elif existing.get("verified_sha256") and verified_copy(stage, existing) and existing.get("size") == source.stat().st_size and existing.get("source_mtime_ns") == source.stat().st_mtime_ns and sha256_file(source) == existing.get("verified_sha256"):
            return existing
        else:
            before = source.stat()
            digestor = hashlib.sha256()
            temporary = destination.with_suffix(destination.suffix + ".part")
            with source.open("rb") as src, temporary.open("wb") as dst:
                while block := src.read(4 * 1024 * 1024):
                    digestor.update(block); dst.write(block)
            shutil.copystat(source, temporary)
            after = source.stat()
            if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
                raise RuntimeError(f"Source changed during copy: {source}")
            check = hashlib.sha256()
            with temporary.open("rb") as copied:
                while block := copied.read(4 * 1024 * 1024): check.update(block)
            digest = digestor.hexdigest()
            if check.hexdigest() != digest: raise RuntimeError(f"Verification failed: {source}")
            os.replace(temporary, destination)
            row["size"] = after.st_size
            row["source_mtime_ns"] = after.st_mtime_ns
        row.update(uid=uid, storage_path="images/" + filename, tags=tags.get(row["id"], []), verified_sha256=digest)
        if isinstance(row.get("palette"), str): row["palette"] = json.loads(row["palette"] or "[]")
        atomic_json(receipt, row)
        return row
    started = time.monotonic(); count = 0; total_bytes = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        for row in pool.map(transfer, records):
            count += 1; total_bytes += row["size"]
            if count % 250 == 0 or count == len(records):
                print(json.dumps({"copied":count,"total":len(records),"bytes":total_bytes,"seconds":round(time.monotonic()-started,1)}), flush=True)
    def table(name):
        return [dict(r) for r in db.execute("SELECT * FROM " + name + " WHERE root_id=?", (root_id,))]
    manifest = {"format":"foldera-owned","version":1,"id":namespace.hex,"name":library["name"],"folders":table("folders"),"folder_settings":table("folder_settings"),"folder_order":table("folder_order"),"collections":[dict(r) for r in db.execute("SELECT * FROM collections WHERE library_id=?", (root_id,))]}
    atomic_json(stage / "library.json", manifest)
    atomic_json(stage / "migration.json", {"status":"verified","root_id":root_id,"source":str(base),"count":count,"bytes":total_bytes,"created":time.time()})
    print("PREPARED " + str(stage), flush=True)

def apply(data, root_id):
    lock = data / "application.lock"
    if lock.exists(): raise RuntimeError("Close the application normally before applying migration")
    db = connect(data); library = dict(db.execute("SELECT * FROM roots WHERE id=?", (root_id,)).fetchone())
    base = Path(library["path"]); stage = base.with_name(base.name + ".foldera-staging")
    receipt = json.loads((stage / "migration.json").read_text(encoding="utf-8"))
    if receipt["status"] != "verified": raise RuntimeError("Staging library has not been verified")
    records = [json.loads(p.read_text(encoding="utf-8")) for p in (stage / "metadata").glob("*.json")]
    actual = {r["id"]: dict(r) for r in db.execute("SELECT * FROM assets WHERE root_id=?", (root_id,))}
    if set(actual) != {r["id"] for r in records}: raise RuntimeError("Catalog changed; prepare again")
    for row in records:
        if not verified_copy(stage, row): raise RuntimeError("Staged file changed or is missing; prepare again")
        source = base / row["rel_path"]
        if not source.resolve().is_relative_to(base.resolve()) or source.is_symlink(): raise RuntimeError("Invalid source path")
        if not source.is_file() and not row.get("missing"): raise RuntimeError(f"Missing source: {source}")
        if source.exists() and (source.stat().st_size != row["size"] or source.stat().st_mtime_ns != row.get("source_mtime_ns")):
            raise RuntimeError(f"Source changed after staging: {source}")
        if source.is_file() and sha256_file(source) != row.get("verified_sha256"):
            raise RuntimeError(f"Source changed after staging: {source}")
        if any(actual[row["id"]].get(k) != row.get(k) for k in ("rel_path","name","rating","favorite","note","source","hidden")):
            raise RuntimeError("Metadata changed; prepare again")
    backup = base.with_name(base.name + ".before-owned-" + time.strftime("%Y%m%d-%H%M%S"))
    snapshot = sqlite3.connect(data / ("catalog-before-owned-" + time.strftime("%Y%m%d-%H%M%S") + ".sqlite3"))
    db.backup(snapshot);snapshot.close()
    os.rename(base, backup)
    committed = False
    try:
        os.rename(stage, base)
        with db:
            columns = {r[1] for r in db.execute("PRAGMA table_info(assets)")}
            for name in ("uid","storage_path","directory"):
                if name not in columns: db.execute(f"ALTER TABLE assets ADD COLUMN {name} TEXT NOT NULL DEFAULT ''")
            if "directory" not in columns:
                db.execute("UPDATE assets SET directory=CASE WHEN instr(rel_path,'/')>0 THEN substr(rel_path,1,length(rel_path)-length(name)-1) ELSE '' END")
            root_columns = {r[1] for r in db.execute("PRAGMA table_info(roots)")}
            if "managed" not in root_columns: db.execute("ALTER TABLE roots ADD COLUMN managed INTEGER NOT NULL DEFAULT 0")
            for row in records:
                path = base / row["storage_path"]
                db.execute("UPDATE assets SET uid=?,storage_path=?,directory=?,mtime_ns=?,identity='',fingerprint=? WHERE id=?", (row["uid"],row["storage_path"],str(Path(row["rel_path"]).parent).replace("\\","/").replace(".", "", 1) if str(Path(row["rel_path"]).parent) == "." else str(Path(row["rel_path"]).parent).replace("\\","/"),path.stat().st_mtime_ns if path.exists() else row["mtime_ns"],row["verified_sha256"],row["id"]))
            db.execute("UPDATE roots SET managed=1 WHERE id=?", (root_id,))
        committed = True
        for row in records:
            row["fingerprint"] = row["verified_sha256"]
            owned = base / row["storage_path"]
            if owned.exists(): row["mtime_ns"] = owned.stat().st_mtime_ns
            atomic_json(base / "metadata" / (row["uid"] + ".json"), row)
        cache = base / ".cache"
        cache.mkdir(exist_ok=True)
        with (cache / "layout.bin").open("wb") as binary:
            binary.write(b"FLAYOUT2")
            for row in records:
                w, h = max(0,row["width"]), max(0,row["height"])
                divisor = math.gcd(w,h)
                if divisor: w,h=w//divisor,h//divisor
                if max(w,h)>65535:
                    scale=65535/max(w,h);w,h=max(1,round(w*scale)),max(1,round(h*scale))
                binary.write(struct.pack("<qHH",row["id"],w,h))
        receipt.update(status="applied",backup=str(backup),applied=time.time())
        atomic_json(base / "migration.json",receipt)
    except BaseException:
        if committed: raise
        if base.exists(): os.rename(base, stage)
        os.rename(backup, base)
        raise
    print(json.dumps(receipt,ensure_ascii=False),flush=True)

if __name__ == "__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--data",type=Path,required=True);parser.add_argument("--root",type=int,required=True)
    parser.add_argument("--apply",action="store_true")
    args=parser.parse_args()
    (apply if args.apply else prepare)(args.data,args.root)
