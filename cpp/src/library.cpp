#include "ui_language.h"
#include "library.h"
#include "library_location.h"
#include "media_metadata.h"
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QFile>
#include <QtCore/QUuid>
#include <QtCore/QSaveFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace Foldera {
namespace {
void ensureAssetFolders(const Catalog& catalog,const QJsonObject& row) {
    const auto root=row.value("root_id").toInteger();if(!catalog.managed(root))return;
    const auto path=row.value("rel_path").toString();validateLogicalPath(path);auto parent=QFileInfo(path).path();
    while(parent!="."&&!parent.isEmpty()){catalog.execute("INSERT OR IGNORE INTO folders(root_id,rel_path) VALUES(?,?)",{root,parent});parent=QFileInfo(parent).path();}
}
QString like(QString value) {return value.replace("\\","\\\\").replace("%","\\%").replace("_","\\_");}
QJsonArray array(const Rows& rows) {QJsonArray result;for(const auto& row:rows) result.append(row);return result;}
QJsonObject decode(QJsonObject row) {
    QJsonArray tags;for(const auto& tag:row.take("tag_names").toString().split(QChar(31),Qt::SkipEmptyParts)) tags.append(tag);
    row["tags"]=tags;row["palette"]=QJsonDocument::fromJson(row.value("palette").toString().toUtf8()).array();return row;
}
QString selection() {return "SELECT a.*,r.path AS root_path,r.name AS root_name,(SELECT group_concat(name,char(31)) FROM (SELECT t.name FROM tags t JOIN asset_tags at ON at.tag_id=t.id WHERE at.asset_id=a.id ORDER BY t.name COLLATE NOCASE)) AS tag_names FROM assets a JOIN roots r ON a.root_id=r.id";}
QString resolveLibraryDirectory(const QString& path) {
    QFileInfo selected(path);
    if(!selected.exists()) throw Error(I18n::text("ui.febb5c993fdc"));
    const auto start=selected.isDir()?selected.canonicalFilePath():selected.dir().canonicalPath();
    auto ancestor=start;
    while(!ancestor.isEmpty()) {
        if(LibraryLocation::boundary(ancestor)) return QDir::toNativeSeparators(ancestor);
        const auto parent=QFileInfo(ancestor).dir().absolutePath();
        if(parent==ancestor) break;
        ancestor=parent;
    }
    QStringList candidates;QSet<QString> visited;int inspected=0;
    std::function<void(const QString&,int)> search=[&](const QString& directory,int depth) {
        const auto key=canonical(directory);if(visited.contains(key))return;visited.insert(key);
        if(++inspected>512) throw Error(I18n::text("library.selection_too_broad"));
        if(LibraryLocation::boundary(directory)) {candidates.append(directory);return;}
        if(depth==3) {
            if(!QDir(directory).entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks).isEmpty())
                throw Error(I18n::text("library.selection_too_broad"));
            return;
        }
        for(const auto& child:QDir(directory).entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDir::Name))
            search(child.absoluteFilePath(),depth+1);
    };
    search(start,0);
    if(candidates.size()>1) throw Error(I18n::text("library.multiple_candidates").arg(candidates.join('\n')));
    if(!candidates.isEmpty()) return QDir::toNativeSeparators(candidates.first());
    if(!selected.isDir()) throw Error(I18n::text("ui.febb5c993fdc"));
    return QDir::toNativeSeparators(start);
}
QString requireDirectory(const QString& path) {const auto actual=QFileInfo(path).canonicalFilePath();if(actual.isEmpty()||!QFileInfo(actual).isDir()) throw Error(Foldera::I18n::text("ui.febb5c993fdc"));return QDir::toNativeSeparators(actual);}
}
QString canonical(const QString& path) {
    auto info=QFileInfo(path);auto actual=info.canonicalFilePath();
    if(actual.isEmpty()) {
        // Resolve existing ancestors too, so junctions cannot escape the library
        // just because the final destination has not been created yet.
        QStringList suffix;auto parent=info.absoluteFilePath();
        while(!QFileInfo::exists(parent)) {const QFileInfo part(parent);suffix.prepend(part.fileName());auto next=part.dir().absolutePath();if(next==parent) break;parent=next;}
        actual=QFileInfo(parent).canonicalFilePath();if(actual.isEmpty()) actual=QFileInfo(parent).absoluteFilePath();
        for(const auto& part:suffix) actual=QDir(actual).filePath(part);
    }
    actual=QDir::cleanPath(QDir::fromNativeSeparators(actual));
#ifdef Q_OS_WIN
    actual=actual.toLower();
#endif
    return actual;
}
bool within(const QString& path,const QString& directory) {const auto p=canonical(path),d=canonical(directory);return p==d||p.startsWith(d.endsWith('/')?d:d+'/');}
void validateFilename(const QString& name) {
    if(name.isEmpty()||name.size()>240||name=="."||name==".."||name.endsWith('.')||name.endsWith(' ')||name.contains(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"))) throw Error(Foldera::I18n::text("ui.4e2d14e4a792")+name);
    if(QRegularExpression("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$",QRegularExpression::CaseInsensitiveOption).match(name.section('.',0,0)).hasMatch()) throw Error(Foldera::I18n::text("ui.f8f4b5aa1dcd")+name);
}
void validateLogicalPath(const QString& path) {
    if(path.isEmpty()||path.contains('\\')||QDir::isAbsolutePath(path)||QDir::cleanPath(path)!=path) throw Error(Foldera::I18n::text("error.invalid_logical_path"));
    for(const auto& part:path.split('/')) validateFilename(part);
}
qint64 modifiedNs(const QString& path) {
#ifdef Q_OS_WIN
    const auto native=QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    auto h=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(h==INVALID_HANDLE_VALUE) throw Error(Foldera::I18n::text("ui.cc9bb908f001")+path);
    FILETIME time{};const bool ok=GetFileTime(h,nullptr,nullptr,&time);CloseHandle(h);if(!ok) throw Error(Foldera::I18n::text("ui.f2aec2cd6eed")+path);
    return qint64(((quint64(time.dwHighDateTime)<<32)|time.dwLowDateTime)-116444736000000000ULL)*100;
#else
    return QFileInfo(path).lastModified().toMSecsSinceEpoch()*1000000;
#endif
}
Catalog::Catalog(const QString& directory,OpenMode mode):owns_(true),readOnly_(mode==OpenMode::ReadOnly),dataDirectory(directory) {
    const auto filename=QDir(directory).filePath("catalog.sqlite3");
    if(mode==OpenMode::ReadOnly&&!QFileInfo::exists(filename)) throw Error(Foldera::I18n::text("error.catalog_unavailable"));
    if(mode==OpenMode::Initialize) QDir().mkpath(QDir(directory).filePath("thumbs"));
    const auto file=filename.toUtf8();database_=foldera_database_open(file.constData(),30000);
    try {if(mode==OpenMode::Initialize) initialize();else execute("PRAGMA query_only=ON");} catch(...) {foldera_database_close(database_);database_=nullptr;throw;}
}
Catalog::Catalog(void* database,const QString& directory):database_(database),dataDirectory(directory) {}
Catalog::~Catalog() {if(owns_&&database_) foldera_database_close(database_);}
QJsonObject Catalog::databaseCall(const QJsonObject& request) const {
    const auto encoded=QJsonDocument(request).toJson(QJsonDocument::Compact);auto* raw=static_cast<char*>(foldera_database_call(database_,encoded.constData()));
    if(!raw) throw Error(Foldera::I18n::text("error.out_of_memory"));const auto result=QJsonDocument::fromJson(raw).object();foldera_free(raw);
    if(!result.value("ok").toBool()) throw Error(result.value("error").toString());return result;
}
QJsonObject Catalog::execute(const QString& sql,const QJsonArray& parameters) const {return databaseCall({{"action","execute"},{"sql",sql},{"parameters",parameters}});}
Rows Catalog::query(const QString& sql,const QJsonArray& parameters) const {
    const auto result=execute(sql,parameters);const auto columns=result.value("columns").toArray();Rows rows;
    for(const auto& cells:result.value("rows").toArray()) {QJsonObject row;auto values=cells.toArray();for(int i=0;i<columns.size();++i) row[columns[i].toString()]=values[i];rows.append(row);}return rows;
}
void Catalog::warn(const QString& message) const {if(!warnings_.contains(message)) warnings_.append(message);}
QString Catalog::takeWarnings() const {const auto result=warnings_.join('\n');warnings_.clear();return result;}
void Catalog::commit() const {
    databaseCall({{"action","commit"}});
    try {syncOwned();} catch(const std::exception& e) {warn(Foldera::I18n::text("ui.974ef9ef65f8")+QString::fromUtf8(e.what()));}
}
void Catalog::rollback() const {databaseCall({{"action","rollback"}});}
void Catalog::transaction(const std::function<void()>& operation) const {try {operation();commit();} catch(...) {rollback();throw;}}
void Catalog::initialize() {
    execute("PRAGMA foreign_keys=ON");execute("PRAGMA journal_mode=WAL");execute("PRAGMA busy_timeout=30000");
    const QString schema=R"SQL(
CREATE TABLE IF NOT EXISTS roots(id INTEGER PRIMARY KEY,path TEXT NOT NULL UNIQUE,name TEXT NOT NULL,last_scan REAL DEFAULT 0);
CREATE TABLE IF NOT EXISTS assets(id INTEGER PRIMARY KEY,root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,rel_path TEXT NOT NULL,name TEXT NOT NULL,ext TEXT NOT NULL,kind TEXT NOT NULL,size INTEGER DEFAULT 0,mtime_ns INTEGER DEFAULT 0,added REAL NOT NULL,width INTEGER DEFAULT 0,height INTEGER DEFAULT 0,palette TEXT DEFAULT '[]',red INTEGER DEFAULT -1,green INTEGER DEFAULT -1,blue INTEGER DEFAULT -1,thumb TEXT DEFAULT '',fingerprint TEXT DEFAULT '',identity TEXT DEFAULT '',rating INTEGER DEFAULT 0 CHECK(rating BETWEEN 0 AND 5),favorite INTEGER DEFAULT 0,note TEXT DEFAULT '',source TEXT DEFAULT '',hidden INTEGER DEFAULT 0,missing INTEGER DEFAULT 0,UNIQUE(root_id,rel_path));
CREATE TABLE IF NOT EXISTS tags(id INTEGER PRIMARY KEY,name TEXT NOT NULL UNIQUE COLLATE NOCASE);
CREATE TABLE IF NOT EXISTS asset_tags(asset_id INTEGER REFERENCES assets(id) ON DELETE CASCADE,tag_id INTEGER REFERENCES tags(id) ON DELETE CASCADE,PRIMARY KEY(asset_id,tag_id));
CREATE INDEX IF NOT EXISTS idx_asset_tags_tag ON asset_tags(tag_id,asset_id);
CREATE TABLE IF NOT EXISTS folder_settings(root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,rel_path TEXT NOT NULL,color TEXT DEFAULT '',PRIMARY KEY(root_id,rel_path));
CREATE TABLE IF NOT EXISTS folder_order(root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,rel_path TEXT NOT NULL,position INTEGER NOT NULL,PRIMARY KEY(root_id,rel_path));
CREATE TABLE IF NOT EXISTS asset_order(root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,scope TEXT NOT NULL,asset_id INTEGER NOT NULL REFERENCES assets(id) ON DELETE CASCADE,position INTEGER NOT NULL,PRIMARY KEY(root_id,scope,asset_id));
CREATE INDEX IF NOT EXISTS idx_asset_order_position ON asset_order(root_id,scope,position);
CREATE TABLE IF NOT EXISTS folders(root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,rel_path TEXT NOT NULL,PRIMARY KEY(root_id,rel_path));
CREATE TABLE IF NOT EXISTS collections(id INTEGER PRIMARY KEY,name TEXT NOT NULL,filters TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS idx_assets_scope ON assets(root_id,hidden,missing);
CREATE INDEX IF NOT EXISTS idx_assets_sort ON assets(mtime_ns);
CREATE INDEX IF NOT EXISTS idx_assets_identity ON assets(root_id,identity);
CREATE INDEX IF NOT EXISTS idx_assets_hash ON assets(fingerprint);
PRAGMA user_version=1;
)SQL";
    databaseCall({{"action","executescript"},{"sql",schema}});
    auto has=[&](const QString& table,const QString& name){for(const auto& row:query("PRAGMA table_info("+table+")")) if(row.value("name")==name) return true;return false;};
    if(!has("assets","ai_score")) execute("ALTER TABLE assets ADD COLUMN ai_score REAL DEFAULT NULL");
    if(!has("assets","ai_model")) execute("ALTER TABLE assets ADD COLUMN ai_model TEXT DEFAULT ''");
    if(!has("assets","ai_mtime_ns")) execute("ALTER TABLE assets ADD COLUMN ai_mtime_ns INTEGER DEFAULT 0");
    if(!has("assets","ai_size")) execute("ALTER TABLE assets ADD COLUMN ai_size INTEGER DEFAULT 0");
    if(!has("roots","archived")) execute("ALTER TABLE roots ADD COLUMN archived INTEGER DEFAULT 0");
    if(!has("collections","library_id")) {
        execute("ALTER TABLE collections ADD COLUMN library_id INTEGER REFERENCES roots(id)");
        const auto all=roots();for(const auto& row:query("SELECT id,filters FROM collections")) {auto f=QJsonDocument::fromJson(row.value("filters").toString().toUtf8()).object();auto id=f.value("root_id").toInteger();if(!id&&!all.isEmpty()) id=all.first().value("id").toInteger();if(id) execute("UPDATE collections SET library_id=? WHERE id=?",{id,row.value("id")});}
    }
    if(!has("roots","library_uid")) execute("ALTER TABLE roots ADD COLUMN library_uid TEXT NOT NULL DEFAULT ''");
    if(!has("folder_settings","icon")) execute("ALTER TABLE folder_settings ADD COLUMN icon TEXT NOT NULL DEFAULT ''");
    if(!has("assets","instance_id")) execute("ALTER TABLE assets ADD COLUMN instance_id TEXT NOT NULL DEFAULT ''");
    if(!has("assets","trash_group")) execute("ALTER TABLE assets ADD COLUMN trash_group TEXT NOT NULL DEFAULT ''");
    if(!has("assets","screenshot")) execute("ALTER TABLE assets ADD COLUMN screenshot INTEGER NOT NULL DEFAULT 0");
    execute("CREATE TABLE IF NOT EXISTS folder_trash(id TEXT PRIMARY KEY,root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,rel_path TEXT NOT NULL,data TEXT NOT NULL)");
    execute("CREATE INDEX IF NOT EXISTS idx_assets_trash_group ON assets(root_id,trash_group,hidden)");
    for(const auto& event:QStringList{"INSERT","UPDATE","DELETE"}) {const auto record=event=="DELETE"?"OLD":"NEW";execute("CREATE TRIGGER IF NOT EXISTS folder_trash_"+event+" AFTER "+event+" ON folder_trash BEGIN INSERT INTO owned_library_dirty(root_id) VALUES("+record+".root_id) ON CONFLICT(root_id) DO UPDATE SET revision=owned_library_dirty.revision+1; END");}
    execute("CREATE INDEX IF NOT EXISTS idx_assets_uninitialized_instance ON assets(id) WHERE instance_id=''");
    if(!has("roots","managed")) execute("ALTER TABLE roots ADD COLUMN managed INTEGER NOT NULL DEFAULT 0");
    if(!has("assets","uid")) execute("ALTER TABLE assets ADD COLUMN uid TEXT NOT NULL DEFAULT ''");
    if(!has("assets","storage_path")) execute("ALTER TABLE assets ADD COLUMN storage_path TEXT NOT NULL DEFAULT ''");
    if(!has("assets","directory")) {
        execute("ALTER TABLE assets ADD COLUMN directory TEXT NOT NULL DEFAULT ''");
        execute("UPDATE assets SET directory=CASE WHEN instr(rel_path,'/')>0 THEN substr(rel_path,1,length(rel_path)-length(name)-1) ELSE '' END");
    }
    for(const auto& event:QStringList{"INSERT","UPDATE OF rel_path,name"}) {
        const auto suffix=event.startsWith("UPDATE")?"update":"insert";
        execute("CREATE TRIGGER IF NOT EXISTS asset_directory_"+QString(suffix)+" AFTER "+event+" ON assets BEGIN UPDATE assets SET directory=CASE WHEN instr(NEW.rel_path,'/')>0 THEN substr(NEW.rel_path,1,length(NEW.rel_path)-length(NEW.name)-1) ELSE '' END WHERE id=NEW.id; END");
    }
    execute("CREATE INDEX IF NOT EXISTS idx_assets_directory ON assets(root_id,hidden,directory,added DESC,id DESC)");
    execute("CREATE INDEX IF NOT EXISTS idx_assets_folder ON assets(root_id,hidden,rel_path)");
    execute("CREATE INDEX IF NOT EXISTS idx_assets_added ON assets(root_id,hidden,added DESC,id DESC)");
    execute("CREATE INDEX IF NOT EXISTS idx_assets_name ON assets(root_id,hidden,name COLLATE NOCASE,id)");
    execute("CREATE UNIQUE INDEX IF NOT EXISTS idx_assets_uid ON assets(uid) WHERE uid<>''");
    execute("CREATE TABLE IF NOT EXISTS owned_dirty(asset_id INTEGER PRIMARY KEY,root_id INTEGER NOT NULL,uid TEXT NOT NULL,revision INTEGER NOT NULL DEFAULT 1)");
    execute("CREATE TABLE IF NOT EXISTS owned_tombstones(root_id INTEGER NOT NULL,uid TEXT NOT NULL,PRIMARY KEY(root_id,uid))");
    execute("CREATE TRIGGER IF NOT EXISTS owned_asset_tombstone AFTER DELETE ON assets WHEN OLD.uid<>'' BEGIN INSERT OR IGNORE INTO owned_tombstones(root_id,uid) VALUES(OLD.root_id,OLD.uid); END");
    execute("CREATE TABLE IF NOT EXISTS owned_library_dirty(root_id INTEGER PRIMARY KEY,revision INTEGER NOT NULL DEFAULT 1)");
    if(!has("owned_dirty","revision")) {
        execute("ALTER TABLE owned_dirty ADD COLUMN revision INTEGER NOT NULL DEFAULT 1");
        execute("ALTER TABLE owned_library_dirty ADD COLUMN revision INTEGER NOT NULL DEFAULT 1");
        for(const auto& event:QStringList{"INSERT","UPDATE","DELETE"})
            for(const auto& table:QStringList{"assets","tags","folders","folder_settings","folder_order","collections"})
                execute("DROP TRIGGER IF EXISTS owned_"+table+"_"+event);
        execute("DROP TRIGGER IF EXISTS owned_tag_names");
    }
    for(const auto& event:QStringList{"INSERT","UPDATE","DELETE"}) {
        const auto record=event=="DELETE"?"OLD":"NEW";
        // Local instance identities protect queued edits; backfilling them must not rewrite library files.
        auto clause=event;
        if(event=="UPDATE") {
            QStringList columns;for(const auto& column:query("PRAGMA table_info(assets)")) if(column.value("name")!="instance_id") columns.append(column.value("name").toString());
            clause+=" OF "+columns.join(',');
        }
        const auto trigger="CREATE TRIGGER owned_assets_"+event+" AFTER "+clause+" ON assets WHEN "+record+".uid<>'' BEGIN INSERT INTO owned_dirty(asset_id,root_id,uid) VALUES("+record+".id,"+record+".root_id,"+record+".uid) ON CONFLICT(asset_id) DO UPDATE SET root_id=excluded.root_id,uid=excluded.uid,revision=owned_dirty.revision+1; END";
        const auto previous=query("SELECT sql FROM sqlite_master WHERE type='trigger' AND name=?",{"owned_assets_"+event});
        if(previous.isEmpty()||previous.first().value("sql").toString()!=trigger) {execute("DROP TRIGGER IF EXISTS owned_assets_"+event);execute(trigger);}
        execute("CREATE TRIGGER IF NOT EXISTS owned_tags_"+event+" AFTER "+event+" ON asset_tags BEGIN INSERT INTO owned_dirty(asset_id,root_id,uid) SELECT id,root_id,uid FROM assets WHERE id="+record+".asset_id AND uid<>'' ON CONFLICT(asset_id) DO UPDATE SET revision=owned_dirty.revision+1; END");
        for(const auto& table:QStringList{"folders","folder_settings","folder_order"})
            execute("CREATE TRIGGER IF NOT EXISTS owned_"+table+"_"+event+" AFTER "+event+" ON "+table+" BEGIN INSERT INTO owned_library_dirty(root_id) VALUES("+record+".root_id) ON CONFLICT(root_id) DO UPDATE SET revision=owned_library_dirty.revision+1; END");
        execute("CREATE TRIGGER IF NOT EXISTS owned_collections_"+event+" AFTER "+event+" ON collections BEGIN INSERT INTO owned_library_dirty(root_id) VALUES("+record+".library_id) ON CONFLICT(root_id) DO UPDATE SET revision=owned_library_dirty.revision+1; END");
    }
    execute("CREATE TRIGGER IF NOT EXISTS owned_tag_names AFTER UPDATE OF name ON tags BEGIN INSERT INTO owned_dirty(asset_id,root_id,uid) SELECT a.id,a.root_id,a.uid FROM assets a JOIN asset_tags at ON at.asset_id=a.id WHERE at.tag_id=NEW.id AND a.uid<>'' ON CONFLICT(asset_id) DO UPDATE SET revision=owned_dirty.revision+1; END");
    execute("UPDATE assets SET instance_id=lower(hex(randomblob(16))) WHERE instance_id=''");
    execute("CREATE TRIGGER IF NOT EXISTS asset_instance AFTER INSERT ON assets WHEN NEW.instance_id='' BEGIN UPDATE assets SET instance_id=lower(hex(randomblob(16))) WHERE id=NEW.id; END");
    // Adopt identities only once for libraries registered before identity tracking.
    for(const auto& root:query("SELECT id,path FROM roots WHERE managed=1 AND library_uid=''")) {
        try {verifyOwned(root.value("id").toInteger());}catch(const std::exception&) {}
    }
    execute("CREATE TABLE IF NOT EXISTS catalog_repairs(name TEXT PRIMARY KEY)");
    if(query("SELECT 1 FROM catalog_repairs WHERE name='owned-kind-20261102'").isEmpty()) {
        for(const auto& row:query("SELECT DISTINCT ext FROM assets WHERE root_id IN (SELECT id FROM roots WHERE managed=1)"))execute("UPDATE assets SET kind=? WHERE ext=? AND kind<>? AND root_id IN (SELECT id FROM roots WHERE managed=1)",{mediaKind(row.value("ext").toString()),row.value("ext"),mediaKind(row.value("ext").toString())});
        execute("INSERT INTO catalog_repairs(name) VALUES('owned-kind-20261102')");
    }
    if(query("SELECT 1 FROM catalog_repairs WHERE name='video-kind-20261105'").isEmpty()) {
        execute("UPDATE assets SET kind='video' WHERE ext IN ('mp4','m4v','mov','mkv','webm','avi','wmv','mpg','mpeg','ts','mts','m2ts','ogv') AND kind<>'video'");
        execute("INSERT INTO catalog_repairs(name) VALUES('video-kind-20261105')");
    }
    if(query("SELECT 1 FROM catalog_repairs WHERE name='audio-kind-20261105'").isEmpty()) {
        execute("UPDATE assets SET kind='audio' WHERE ext IN ('mp3','wav','flac','m4a','aac','ogg','oga','opus','wma','aif','aiff','alac') AND kind<>'audio'");
        execute("INSERT INTO catalog_repairs(name) VALUES('audio-kind-20261105')");
    }
    // Initialization runs before the main window and for worker/read connections.
    // Persist migrations here; LibrarySession retries durable file writes off the GUI thread.
    databaseCall({{"action","commit"}});
}
Rows Catalog::roots(bool archived) const {return query("SELECT * FROM roots"+QString(archived?"":" WHERE archived=0")+" ORDER BY name COLLATE NOCASE");}
QJsonObject Catalog::openLibrary(const QString& path) {
    const auto actual=resolveLibraryDirectory(path);
    if(LibraryLocation::boundary(actual)&&!QFileInfo::exists(QDir(actual).filePath("library.json")))
        throw Error(I18n::text("error.cannot_read_library_manifest"));
    for(const auto& root:roots(true)) if(canonical(root.value("path").toString())==canonical(actual)) {
        if(managed(root.value("id").toInteger())) verifyOwned(root.value("id").toInteger());
        else if(QFileInfo::exists(QDir(actual).filePath("library.json"))) restoreOwned(root.value("id").toInteger());
        // Opening an indexed library must not drain unrelated durable JSON writes.
        execute("UPDATE roots SET archived=0 WHERE id=?",{root.value("id")});databaseCall({{"action","commit"}});return {{"id",root.value("id")},{"created",false}};
    }
    QFile manifestFile(QDir(actual).filePath("library.json"));
    if(manifestFile.open(QIODevice::ReadOnly)) {
        const auto manifest=QJsonDocument::fromJson(manifestFile.readAll()).object();
        for(const auto& root:roots(true)) {
            auto identity=root.value("library_uid");if(identity.toString().isEmpty()&&managed(root.value("id").toInteger())) {try{verifyOwned(root.value("id").toInteger(),actual);identity=manifest.value("id");}catch(const std::exception&) {}}
            if(manifest.value("id").toString().isEmpty()||identity!=manifest.value("id"))continue;
            bool originalAvailable=true;try{verifyOwned(root.value("id").toInteger());}catch(const std::exception&){originalAvailable=false;}
            if(!originalAvailable){relinkRoot(root.value("id").toInteger(),actual,false);execute("UPDATE roots SET archived=0 WHERE id=?",{root.value("id")});databaseCall({{"action","commit"}});return {{"id",root.value("id")},{"created",false},{"relocated",true}};}
            throw Error(Foldera::I18n::text("ui.b2f2ba65b2c1"));}
    }
    auto name=QFileInfo(actual).fileName();if(name.isEmpty()) name=actual;
    qint64 id=0;
    try {
        id=execute("INSERT INTO roots(path,name) VALUES(?,?)",{actual,name}).value("lastrowid").toInteger();
        if(QFileInfo::exists(QDir(actual).filePath("library.json"))) restoreOwned(id);
        else if(QDir(actual).entryList(QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Hidden).isEmpty()) {
            // Bootstrap the manifest before normal writes; normal sync never creates a missing library.
            const auto uid=QUuid::createUuid().toString(QUuid::Id128);
            QSaveFile output(QDir(actual).filePath("library.json"));const auto bytes=QJsonDocument(QJsonObject{{"format","foldera-owned"},{"version",1},{"id",uid},{"name",name}}).toJson();
            if(!output.open(QIODevice::WriteOnly)||output.write(bytes)!=bytes.size()||!output.commit()) throw Error(Foldera::I18n::text("ui.8a26ab9b2ed6"));
            execute("UPDATE roots SET managed=1,library_uid=? WHERE id=?",{uid,id});execute("INSERT OR IGNORE INTO owned_library_dirty(root_id) VALUES(?)",{id});commit();
        } else commit();
    } catch(...) {rollback();throw;}
    return {{"id",id},{"created",true}};
}
qint64 Catalog::addRoot(const QString& path) {const auto actual=requireDirectory(path);for(const auto& r:roots()) if(within(actual,r.value("path").toString())||within(r.value("path").toString(),actual)) throw Error(Foldera::I18n::text("ui.9784bbad34b6")+r.value("path").toString());return openLibrary(actual).value("id").toInteger();}
void Catalog::relinkRoot(qint64 id,const QString& path,bool sync) {
    const auto actual=resolveLibraryDirectory(path);for(const auto& r:roots()) if(r.value("id").toInteger()!=id&&(within(actual,r.value("path").toString())||within(r.value("path").toString(),actual))) throw Error(Foldera::I18n::text("ui.6d9449d9e9a1"));
    if(managed(id)) verifyOwned(id,actual);
    try {
        execute("UPDATE roots SET path=?,name=? WHERE id=?",{actual,QFileInfo(actual).fileName(),id});
        // Owned storage paths are relative to the root. A rename changes neither
        // the assets nor their missing state and must not dirty every sidecar.
        if(!managed(id))execute("UPDATE assets SET missing=0 WHERE root_id=? AND missing<>0",{id});
        if(sync)commit();else databaseCall({{"action","commit"}});
    }catch(...){rollback();throw;}
}
QString Catalog::pathFor(const QJsonObject& row) const {if(row.isEmpty()) return {};auto path=row.value("root_path").toString();if(path.isEmpty()) {const auto result=query("SELECT path FROM roots WHERE id=?",{row.value("root_id")});if(result.isEmpty()) return {};path=result.first().value("path").toString();}return QDir::toNativeSeparators(QDir(path).filePath(row.value("storage_path").toString().isEmpty()?row.value("rel_path").toString():row.value("storage_path").toString()));}
Rows Catalog::assets(const QJsonObject& f) const {
    QStringList conditions{"a.hidden=?",supportedAssetCondition("a.")};const auto view=f.value("view").toString("all");QJsonArray args{int(view=="removed")};
    if(view=="favorites") conditions<<"a.favorite=1";
    else if(view=="highrating") conditions<<"a.rating>=4";
    else if(view=="screenshots") conditions<<"a.screenshot=1";
    else if(view=="untagged") conditions<<"NOT EXISTS(SELECT 1 FROM asset_tags WHERE asset_id=a.id)";
    else if(view=="missing") conditions<<"a.missing=1";
    else if(view=="recent") {conditions<<"a.added>=?";args.append(QDateTime::currentMSecsSinceEpoch()/1000.0-7*86400);}
    else if(view=="duplicates") {
        // Materialize duplicate groups once, rather than grouping the library for every asset.
        QString scope;
        if(f.value("root_id").toInteger()) {scope=" AND root_id=?";args.append(f.value("root_id"));}
        conditions<<"a.fingerprint<>'' AND (a.root_id,a.fingerprint) IN (SELECT root_id,fingerprint FROM assets WHERE hidden=0 AND missing=0 AND fingerprint<>''"+scope+" GROUP BY root_id,fingerprint HAVING COUNT(*)>1)";
    }
    if(view=="removed"&&f.contains("trash_group")) {conditions<<"a.trash_group=?";args.append(f.value("trash_group"));}
    if(view=="removed"&&f.value("_ungrouped_trash").toBool()) conditions<<"a.trash_group=''";
    if(f.contains("ids")) {QStringList placeholders;for(const auto& value:f.value("ids").toArray()) {bool valid=false;auto id=value.isString()?value.toString().toLongLong(&valid):value.toInteger();if(!value.isString()) valid=value.isDouble()&&id>=0;if(valid) {placeholders<<"?";args.append(id);}}conditions<<(placeholders.isEmpty()?"0":"a.id IN ("+placeholders.join(',')+")");}
    if(f.value("root_id").toInteger()) {conditions<<"a.root_id=?";args.append(f.value("root_id"));}
    auto folder=QDir::fromNativeSeparators(f.value("folder").toString());while(folder.startsWith('/')) folder.remove(0,1);while(folder.endsWith('/')) folder.chop(1);
    if(!folder.isEmpty()) {conditions<<"a.rel_path>=? AND a.rel_path<?";args.append(folder+'/');args.append(folder+'0');}
    if(f.value("direct_children").toBool()&&f.value("query").toString().trimmed().isEmpty()) {conditions<<"a.directory=?";args.append(folder);}
    if(!f.value("kind").toString().isEmpty()) {conditions<<"a.kind=?";args.append(f.value("kind"));}
    if(f.value("rating").toInt()) {conditions<<"a.rating>=?";args.append(f.value("rating"));}
    if(!f.value("extension").toString().isEmpty()) {auto ext=f.value("extension").toString().toLower();while(ext.startsWith('.')) ext.remove(0,1);conditions<<"a.ext=?";args.append(ext);}
    for(const auto& tag:f.value("tags").toArray()) {conditions<<"EXISTS(SELECT 1 FROM asset_tags at JOIN tags t ON t.id=at.tag_id WHERE at.asset_id=a.id AND t.name=? COLLATE NOCASE)";args.append(tag);}
    for(const auto& word:f.value("query").toString().split(QRegularExpression("\\s+"),Qt::SkipEmptyParts)) {conditions<<"(a.name LIKE ? ESCAPE '\\' OR a.rel_path LIKE ? ESCAPE '\\' OR a.note LIKE ? ESCAPE '\\' OR a.source LIKE ? ESCAPE '\\' OR EXISTS(SELECT 1 FROM asset_tags at JOIN tags t ON t.id=at.tag_id WHERE at.asset_id=a.id AND t.name LIKE ? ESCAPE '\\'))";for(int i=0;i<5;++i) args.append('%'+like(word)+'%');}
    const auto color=f.value("color").toString();if(!color.isEmpty()) {if(!QRegularExpression("^#[0-9a-fA-F]{6}$").match(color).hasMatch()) throw Error(Foldera::I18n::text("error.invalid_color"));conditions<<"a.red>=0 AND ((a.red-?)*(a.red-?)+(a.green-?)*(a.green-?)+(a.blue-?)*(a.blue-?))<22000";for(int i:{1,3,5}) {const int v=color.mid(i,2).toInt(nullptr,16);args.append(v);args.append(v);}}
    for(const auto& pair:QList<QPair<QString,QString>>{{"min_width","a.width"},{"min_size","a.size"},{"added_after","a.added"}}) if(f.value(pair.first).toDouble()) {conditions<<pair.second+">=?";args.append(f.value(pair.first));}
    const QMap<QString,QString> sorts{{"added","a.added"},{"name","a.name COLLATE NOCASE"},{"modified","a.mtime_ns"},{"size","a.size"},{"rating","a.rating"},{"type","a.ext"},{"dimensions","a.width*a.height"},{"random","a.id*1103515245%2147483647"}};
    const bool manual=f.value("sort")=="manual";
    auto order=sorts.value(f.value("sort").toString(),"a.added");
    if(manual) {order="COALESCE((SELECT position FROM asset_order o WHERE o.root_id=a.root_id AND o.scope=? AND o.asset_id=a.id),9223372036854775807) ASC,a.added DESC,a.id DESC";args.append(assetOrderScope(f));}
    else if(f.value("sort")=="used") {order="COALESCE((SELECT CAST(j.key AS INTEGER) FROM json_each(?) j WHERE CAST(j.value AS INTEGER)=a.id),2147483647)";args.append(QString::fromUtf8(QJsonDocument(f.value("ids").toArray()).toJson(QJsonDocument::Compact)));}
    else if(view=="duplicates") order="a.fingerprint, "+order;
    const auto base=f.value("_ids_only").toBool()?QString("SELECT a.id,a.kind FROM assets a JOIN roots r ON a.root_id=r.id"):selection();
    const auto limit=f.value("_limit").toInt();
    const auto suffix=limit>0?QString(" LIMIT %1 OFFSET %2").arg(limit).arg(qMax(0,f.value("_offset").toInt())):QString();
    Rows result;for(auto row:query(base+" WHERE "+conditions.join(" AND ")+" ORDER BY "+order+(manual?QString():(f.value("ascending").toBool()?" ASC":" DESC"))+",a.id DESC"+suffix,args)) result.append(f.value("_ids_only").toBool()?row:decode(row));return result;
}
QJsonObject Catalog::asset(qint64 id) const {const auto rows=query(selection()+" WHERE a.id=?",{id});return rows.isEmpty()?QJsonObject():decode(rows.first());}
Rows Catalog::displayRows(const QJsonObject& filters,const QString& defaultFolderColor) const {
    auto queryFilters=filters;
    if(filters.value("view")=="removed"&&!filters.contains("trash_group"))queryFilters["_ungrouped_trash"]=true;
    auto result=displayFolders(filters,defaultFolderColor);
    result+=filters.value("_basic").toBool()?basicAssets(queryFilters):assets(queryFilters);
    return result;
}
Rows Catalog::displayFolders(const QJsonObject& filters,const QString& defaultFolderColor) const {
    const bool trash=filters.value("view")=="removed";
    if(trash) {
        if(filters.contains("trash_group"))return {};
        Rows folders;for(const auto& group:query("SELECT id,rel_path,data FROM folder_trash WHERE root_id=? ORDER BY rel_path COLLATE NOCASE",{filters.value("root_id")})) {
            const auto path=group.value("rel_path").toString(),name=QFileInfo(path).fileName();bool matches=true;for(const auto& word:filters.value("query").toString().split(QRegularExpression("\\s+"),Qt::SkipEmptyParts))if(!name.contains(word,Qt::CaseInsensitive))matches=false;if(!matches)continue;
            QJsonObject appearance;for(const auto& value:QJsonDocument::fromJson(group.value("data").toString().toUtf8()).object().value("folder_settings").toArray())if(value.toObject().value("rel_path")==path){appearance=value.toObject();break;}
            folders.append({{"id","trash:"+group.value("id").toString()},{"is_folder",true},{"type","folder"},{"kind","folder"},{"root_id",filters.value("root_id")},{"folder",path},{"rel_path",path},{"name",name},{"trash_group",group.value("id")},{"color",appearance.value("color").toString().isEmpty()?defaultFolderColor:appearance.value("color").toString()},{"icon",appearance.value("icon").toString()}});
        }return folders;
    }
    if(!filters.value("query").toString().trimmed().isEmpty()||!filters.value("direct_children").toBool()||filters.value("hide_subfolders").toBool()) return {};
    const auto rootId=filters.value("root_id").toInteger();QJsonObject root;for(const auto& candidate:roots()) if(candidate.value("id").toInteger()==rootId) {root=candidate;break;}if(root.isEmpty()) return {};
    auto parent=filters.value("folder").toString();while(parent.startsWith('/')) parent.remove(0,1);while(parent.endsWith('/')) parent.chop(1);
    QMap<QString,QString> colors,icons;for(const auto& row:query("SELECT rel_path,color,icon FROM folder_settings WHERE root_id=?",{rootId})) {colors[row.value("rel_path").toString()]=row.value("color").toString();icons[row.value("rel_path").toString()]=row.value("icon").toString();}
    Rows folders;for(const auto& rel:folderPaths(rootId)) {
        auto direct=QFileInfo(rel).path();if(direct==".") direct.clear();if(direct!=parent) continue;const auto name=QFileInfo(rel).fileName();bool matches=true;for(const auto& word:filters.value("query").toString().split(QRegularExpression("\\s+"),Qt::SkipEmptyParts)) if(!name.toCaseFolded().contains(word.toCaseFolded())) {matches=false;break;}if(!matches) continue;
        const auto prefix=rel+'/';QJsonArray previews;for(const auto& row:query("SELECT thumb FROM assets WHERE root_id=? AND hidden=0 AND missing=0 AND thumb<>'' AND kind IN ('image','vector','design','video') AND rel_path>=? AND rel_path<? ORDER BY name COLLATE NOCASE,id LIMIT 3",{rootId,prefix,rel+'0'})) previews.append(row.value("thumb"));
        folders.append({{"id",QString("folder:%1:%2").arg(rootId).arg(rel)},{"is_folder",true},{"type","folder"},{"kind","folder"},{"root_id",rootId},{"root_path",root.value("path")},{"folder",rel},{"rel_path",rel},{"path",QDir::toNativeSeparators(QDir(root.value("path").toString()).filePath(rel))},{"name",name},{"ext",""},{"width",0},{"height",0},{"size",0},{"thumb",""},{"preview_thumbs",previews},{"favorite",0},{"rating",0},{"missing",0},{"tags",QJsonArray()},{"note",""},{"source",""},{"palette",QJsonArray()},{"color",colors.value(rel).isEmpty()?defaultFolderColor:colors.value(rel)},{"icon",icons.value(rel)}});
    }
    return folders;
}
void Catalog::update(const QJsonArray& ids,const QJsonObject& changes) {
    const QSet<QString> allowed{"name","rel_path","mtime_ns","fingerprint","rating","favorite","note","source","hidden","missing"};QStringList assignments;QJsonArray values;
    for(auto i=changes.begin();i!=changes.end();++i) if(allowed.contains(i.key())) {assignments<<i.key()+"=?";values.append(i.value());}
    if(changes.contains("hidden")&&changes.value("hidden").toInt()==0)assignments<<"trash_group=''";
    if(assignments.isEmpty()||ids.isEmpty()) return;
    transaction([&]{for(const auto& id:ids) {if(changes.contains("hidden")&&changes.value("hidden").toInt()==0)ensureAssetFolders(*this,asset(id.toInteger()));auto p=values;p.append(id);execute("UPDATE assets SET "+assignments.join(',')+" WHERE id=?",p);}});
}
QJsonArray Catalog::snapshot(const QJsonArray& ids) const {QJsonArray result;for(const auto& id:ids) {const auto row=asset(id.toInteger());if(row.isEmpty()) continue;QJsonObject item;for(const auto& key:{"id","root_id","uid","instance_id","rating","favorite","note","source","hidden","trash_group","tags"}) item[key]=row.value(key);result.append(item);}return result;}
void Catalog::restore(const QJsonArray& rows) {transaction([&]{for(const auto& value:rows) {const auto row=value.toObject();const auto current=asset(row.value("id").toInteger());if(!row.contains("instance_id")||current.value("instance_id")!=row.value("instance_id")||current.value("root_id")!=row.value("root_id")) continue;if(row.value("hidden").toInt()==0)ensureAssetFolders(*this,current);execute("UPDATE assets SET rating=?,favorite=?,note=?,source=?,hidden=?,trash_group=? WHERE id=?",{row.value("rating"),row.value("favorite"),row.value("note"),row.value("source"),row.value("hidden"),row.value("trash_group").toString(),row.value("id")});setTags(row.value("id").toInteger(),row.value("tags").toArray());}});}
void Catalog::setTags(qint64 id,const QJsonArray& names) {
    execute("DELETE FROM asset_tags WHERE asset_id=?",{id});QSet<QString> seen;
    for(const auto& raw:names) {auto name=raw.toString().trimmed().left(80);if(name.isEmpty()||seen.contains(name)) continue;seen.insert(name);execute("INSERT OR IGNORE INTO tags(name) VALUES(?)",{name});const auto tag=query("SELECT id FROM tags WHERE name=? COLLATE NOCASE",{name}).first();execute("INSERT OR IGNORE INTO asset_tags(asset_id,tag_id) VALUES(?,?)",{id,tag.value("id")});}
}
void Catalog::setTags(const QJsonArray& ids,const QJsonArray& names,const QString& mode,bool commitChanges) {
    if(mode!="add"&&mode!="remove"&&mode!="replace") throw Error(Foldera::I18n::text("error.invalid_tag_operation"));
    QJsonArray normalized;QSet<QString> seen;
    for(const auto& raw:names) {const auto name=raw.toString().trimmed().left(80);if(name.isEmpty()||seen.contains(name.toCaseFolded())) continue;seen.insert(name.toCaseFolded());normalized.append(name);}
    const auto selected=QString::fromUtf8(QJsonDocument(ids).toJson(QJsonDocument::Compact));
    const auto values=QString::fromUtf8(QJsonDocument(normalized).toJson(QJsonDocument::Compact));
    auto apply=[&] {
        if(mode!="remove") execute("INSERT OR IGNORE INTO tags(name) SELECT value FROM json_each(?)",{values});
        if(mode!="add") execute("DELETE FROM asset_tags WHERE asset_id IN (SELECT value FROM json_each(?)) AND tag_id "+QString(mode=="remove"?"IN":"NOT IN")+" (SELECT t.id FROM tags t JOIN json_each(?) j ON t.name=j.value COLLATE NOCASE)",{selected,values});
        if(mode!="remove") execute("INSERT OR IGNORE INTO asset_tags(asset_id,tag_id) SELECT a.id,t.id FROM assets a JOIN json_each(?) j ON a.id=j.value CROSS JOIN tags t JOIN json_each(?) n ON t.name=n.value COLLATE NOCASE",{selected,values});
    };
    if(commitChanges) transaction(apply);else apply();
}
Rows Catalog::tags(qint64 root) const {return query("SELECT t.id,t.name,COUNT(CASE WHEN a.hidden=0 THEN 1 END) AS count FROM tags t LEFT JOIN asset_tags at ON t.id=at.tag_id LEFT JOIN assets a ON a.id=at.asset_id"+QString(root?" WHERE a.root_id=?":"")+" GROUP BY t.id ORDER BY t.name COLLATE NOCASE",root?QJsonArray{root}:QJsonArray());}
void Catalog::renameTag(qint64 id,const QString& name,qint64 root) {
    const auto trimmed=name.trimmed();if(trimmed.isEmpty()) return;const auto old=query("SELECT name FROM tags WHERE id=?",{id});if(old.isEmpty()) return;
    transaction([&]{if(!root) {execute("UPDATE tags SET name=? WHERE id=?",{trimmed,id});return;}for(const auto& row:query("SELECT a.id FROM assets a JOIN asset_tags at ON at.asset_id=a.id WHERE a.root_id=? AND at.tag_id=?",{root,id})) {QJsonArray names;for(const auto& tag:asset(row.value("id").toInteger()).value("tags").toArray()) names.append(tag.toString().compare(old.first().value("name").toString(),Qt::CaseInsensitive)==0?QJsonValue(trimmed):tag);setTags(row.value("id").toInteger(),names);}});
}
void Catalog::deleteTag(qint64 id,qint64 root) {transaction([&]{execute(root?"DELETE FROM asset_tags WHERE tag_id=? AND asset_id IN (SELECT id FROM assets WHERE root_id=?)":"DELETE FROM tags WHERE id=?",root?QJsonArray{id,root}:QJsonArray{id});});}
QStringList Catalog::folderPaths(qint64 root) const {
    QSet<QString> result;for(const auto& row:query("SELECT rel_path FROM folders WHERE root_id=?",{root})) if(!row.value("rel_path").toString().isEmpty()) result.insert(row.value("rel_path").toString());
    if(!managed(root)) for(const auto& row:query("SELECT rel_path FROM assets WHERE root_id=?",{root})) {auto path=row.value("rel_path").toString();while(path.contains('/')) {path=path.left(path.lastIndexOf('/'));result.insert(path);}}
    auto values=result.values();const auto positions=folderOrder(root);auto parent=[](const QString& path){return path.contains('/')?path.left(path.lastIndexOf('/')):QString(".");};
    std::sort(values.begin(),values.end(),[&](const QString& a,const QString& b){if(a.count('/')!=b.count('/')) return a.count('/')<b.count('/');const auto ap=parent(a),bp=parent(b);if(ap!=bp) return ap<bp;const auto ai=positions.value(a).toInt(1000000000),bi=positions.value(b).toInt(1000000000);if(ai!=bi) return ai<bi;return a.toCaseFolded()<b.toCaseFolded();});return values;
}
QJsonObject Catalog::folderOrder(qint64 root) const {QJsonObject result;for(const auto& row:query("SELECT rel_path,position FROM folder_order WHERE root_id=?",{root})) result[row.value("rel_path").toString()]=row.value("position");return result;}
void Catalog::setFolderOrder(qint64 root,const QJsonObject& positions) {transaction([&]{execute("DELETE FROM folder_order WHERE root_id=?",{root});for(auto i=positions.begin();i!=positions.end();++i) execute("INSERT INTO folder_order(root_id,rel_path,position) VALUES(?,?,?)",{root,i.key(),i.value()});});}
void Catalog::placeFolders(qint64 root,const QStringList& paths,const QString& anchor,bool after) {
    const auto parent=QFileInfo(anchor).path();QStringList siblings,selected;for(const auto& path:folderPaths(root)) if(QFileInfo(path).path()==parent) {if(paths.contains(path)) selected.append(path);else siblings.append(path);}
    if(selected.isEmpty()||paths.contains(anchor)) return;const auto at=siblings.indexOf(anchor);if(at<0) throw Error(Foldera::I18n::text("error.folder_anchor_missing"));int offset=at+int(after);for(const auto& path:selected) siblings.insert(offset++,path);auto positions=folderOrder(root);for(int i=0;i<siblings.size();++i) positions[siblings[i]]=i;setFolderOrder(root,positions);
}
QJsonObject Catalog::counts(qint64 root) const {
    QJsonArray args{QDateTime::currentMSecsSinceEpoch()/1000.0-7*86400};if(root) args.append(root);
    auto result=query("SELECT COUNT(CASE WHEN hidden=0 THEN 1 END) total,COUNT(CASE WHEN hidden=0 AND favorite=1 THEN 1 END) favorites,COUNT(CASE WHEN hidden=1 AND trash_group='' THEN 1 END) removed,COUNT(CASE WHEN hidden=0 AND missing=1 THEN 1 END) missing,COUNT(CASE WHEN hidden=0 AND added>=? THEN 1 END) recent,COALESCE(SUM(CASE WHEN hidden=0 THEN size ELSE 0 END),0) bytes FROM assets WHERE "+supportedAssetCondition()+QString(root?" AND root_id=?":""),args).first();
    result["screenshots"]=query("SELECT COUNT(*) n FROM assets WHERE "+supportedAssetCondition()+" AND hidden=0 AND screenshot=1"+QString(root?" AND root_id=?":""),root?QJsonArray{root}:QJsonArray()).first().value("n");
    result["untagged"]=query("SELECT COUNT(*) n FROM assets a WHERE "+supportedAssetCondition("a.")+" AND hidden=0 AND NOT EXISTS(SELECT 1 FROM asset_tags WHERE asset_id=a.id)"+QString(root?" AND root_id=?":""),root?QJsonArray{root}:QJsonArray()).first().value("n");result["all"]=result.value("total");result["removed"]=result.value("removed").toInteger()+query("SELECT COUNT(*) n FROM folder_trash"+QString(root?" WHERE root_id=?":""),root?QJsonArray{root}:QJsonArray()).first().value("n").toInteger();return result;
}
Rows Catalog::collections(qint64 root) const {Rows result;for(const auto& row:query("SELECT * FROM collections"+QString(root?" WHERE library_id=?":"")+" ORDER BY id",root?QJsonArray{root}:QJsonArray())) result.append({{"id",row.value("id")},{"name",row.value("name")},{"filters",QJsonDocument::fromJson(row.value("filters").toString().toUtf8()).object()}});return result;}
void Catalog::saveCollection(const QString& name,const QJsonObject& filters,qint64 root) {if(!root) root=filters.value("root_id").toInteger();if(!root) {const auto all=roots();if(all.size()==1) root=all.first().value("id").toInteger();}execute("INSERT INTO collections(name,filters,library_id) VALUES(?,?,?)",{name,QString::fromUtf8(QJsonDocument(filters).toJson(QJsonDocument::Compact)),root?QJsonValue(root):QJsonValue(QJsonValue::Null)});commit();}
void Catalog::backup(const QString& path) const {databaseCall({{"action","backup"},{"destination",path}});}
QJsonValue Catalog::dispatch(const QJsonObject& r) {
    const auto method=r.value("method").toString();const auto id=r.value("id").toInteger(),root=r.value("root_id").toInteger();
    if(method=="roots") return array(roots(r.value("archived").toBool()));
    if(method=="open_library") return openLibrary(r.value("path").toString());
    if(method=="add_root") return addRoot(r.value("path").toString());
    if(method=="archive_library") {execute("UPDATE roots SET archived=? WHERE id=?",{int(r.value("archived").toBool(true)),root});commit();return {};}
    if(method=="rename_library") {execute("UPDATE roots SET name=? WHERE id=?",{r.value("name"),root});commit();return {};}
    if(method=="remove_root") {execute("DELETE FROM roots WHERE id=?",{root});commit();return {};}
    if(method=="relink_root") {relinkRoot(root,r.value("path").toString());return {};}
    if(method=="path_for") {const auto path=pathFor(r.value("row").toObject());return path.isEmpty()?QJsonValue(QJsonValue::Null):QJsonValue(path);}
    if(method=="assets") return array(assets(r.value("filters").toObject()));
    if(method=="display_rows") return array(displayRows(r.value("filters").toObject(),r.value("folder_color").toString()));
    if(method=="asset") {const auto row=asset(id);return row.isEmpty()?QJsonValue(QJsonValue::Null):QJsonValue(row);}
    if(method=="update") {update(r.value("ids").toArray(),r.value("changes").toObject());return {};}
    if(method=="metadata_snapshot") return snapshot(r.value("ids").toArray());
    if(method=="restore_metadata") {restore(r.value("snapshot").toArray());return {};}
    if(method=="set_tags") {setTags(r.value("ids").toArray(),r.value("names").toArray(),r.value("mode").toString("replace"));return {};}
    if(method=="_set_tags") {setTags(id,r.value("names").toArray());return {};}
    if(method=="tags") return array(tags(root));
    if(method=="rename_tag") {renameTag(id,r.value("name").toString(),root);return {};}
    if(method=="delete_tag") {deleteTag(id,root);return {};}
    if(method=="folder_paths") return QJsonArray::fromStringList(folderPaths(root));
    if(method=="folder_order") return folderOrder(root);
    if(method=="set_folder_order") {setFolderOrder(root,r.value("positions").toObject());return {};}
    if(method=="place_folders") {QStringList paths;for(const auto& v:r.value("paths").toArray()) paths.append(v.toString());placeFolders(root,paths,r.value("anchor").toString(),r.value("after").toBool());return {};}
    if(method=="counts") return counts(root);
    if(method=="initialize") {initialize();return {};}
    if(method=="collections") return array(collections(root));
    if(method=="save_collection") {saveCollection(r.value("name").toString(),r.value("filters").toObject(),root);return {};}
    if(method=="delete_collection") {execute("DELETE FROM collections WHERE id=?",{id});commit();return {};}
    if(method=="backup") {backup(r.value("destination").toString());return {};}
    throw Error(Foldera::I18n::text("error.unsupported_catalog_method")+method);
}
}

extern "C" FOLDERA_API void* foldera_catalog_call(void* database,const char* directory,const char* request) {
    QJsonObject result;try {Foldera::Catalog catalog(database,QString::fromUtf8(directory));result={{"ok",true},{"value",catalog.dispatch(QJsonDocument::fromJson(request).object())}};}
    catch(const std::exception& error) {result={{"ok",false},{"error",QString::fromUtf8(error.what())}};}
    auto data=QJsonDocument(result).toJson(QJsonDocument::Compact);auto* memory=std::malloc(size_t(data.size())+1);if(memory) {std::memcpy(memory,data.constData(),size_t(data.size()));static_cast<char*>(memory)[data.size()]=0;}return memory;
}
